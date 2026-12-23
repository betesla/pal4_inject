#include "media_observation_hooks.h"

#include <atomic>
#include <filesystem>
#include <cstdint>
#include <sstream>
#include <string>

#include <windows.h>

#include "feature_providers.h"
#include "hook_logging.h"
#include "mod_session.h"
#include "pal4inject/ida_addresses.h"
#include "pal4inject/loose_file_overlay.h"
#include "runtime_state.h"

namespace pal4::inject {
namespace {

using AudioSystemPlaySampleFn = std::uint32_t* (__thiscall*)(
    void*, std::uint32_t*, const char*, int);
using GiPlayMovieFn = int (__cdecl*)(void*);
using BinkPlayerOpenVideoFn = char (__thiscall*)(void*, const char*, float, char);
using BinkPlayerOpenFileFn = char (__thiscall*)(void*, const char*, char);
using AudioManagerGetInstanceFn = float* (__cdecl*)();
using BinkPlayerSetVideoParametersFn = void* (__thiscall*)(void*, char);

AudioSystemPlaySampleFn g_original_audio_system_play_sample = nullptr;
GiPlayMovieFn g_original_gi_play_movie = nullptr;
BinkPlayerOpenVideoFn g_original_bink_player_open_video = nullptr;
BinkPlayerOpenFileFn g_original_bink_player_open_file = nullptr;
thread_local unsigned int g_gi_talk_voice_request_depth = 0;
std::atomic<void*> g_last_gi_talk_audio_manager{nullptr};
std::atomic<std::uint32_t> g_last_gi_talk_sample_id{0};

template <typename T>
bool ReadCurrentProcessValue(const void* const address, T* const out) {
    if (!address || !out) {
        return false;
    }
    SIZE_T bytes_read = 0;
    return ReadProcessMemory(
               GetCurrentProcess(), address, out, sizeof(T), &bytes_read) != FALSE &&
        bytes_read == sizeof(T);
}

bool ApplyVolumeToSample(void* audio, std::uint32_t sample, float multiplier, std::string* error) {
    const auto* feature = DialogueVolumeProvider();
    if (!feature) return false;
    char message[256]{};
    const bool applied = feature->apply_gain(audio, sample, multiplier, message, sizeof(message)) != 0;
    if (error) *error = message;
    return applied;
}

std::string ReadBoundedCString(const char* const address) {
    if (!address) {
        return {};
    }
    constexpr std::size_t kMaxLength = 511;
    std::string value;
    value.reserve(128);
    for (std::size_t offset = 0; offset < kMaxLength; ++offset) {
        char byte = '\0';
        SIZE_T bytes_read = 0;
        if (!ReadProcessMemory(
                GetCurrentProcess(),
                address + offset,
                &byte,
                sizeof(byte),
                &bytes_read) ||
            bytes_read != sizeof(byte)) {
            return {};
        }
        if (byte == '\0') {
            return value;
        }
        value.push_back(byte);
    }
    return {}; // Unterminated or oversized input is not a resource path.
}

std::string ResourceStem(const std::string& resource) {
    const auto slash = resource.find_last_of("/\\");
    const auto begin = slash == std::string::npos ? 0 : slash + 1;
    const auto dot = resource.find_last_of('.');
    const auto end = dot == std::string::npos || dot < begin ? resource.size() : dot;
    return resource.substr(begin, end - begin);
}

std::string ReadGameStringArg(void* const argument) {
    if (!argument) {
        return {};
    }
    const char* text = nullptr;
    SIZE_T bytes_read = 0;
    if (!ReadProcessMemory(
            GetCurrentProcess(),
            static_cast<const unsigned char*>(argument) + sizeof(std::uint32_t),
            &text,
            sizeof(text),
            &bytes_read) ||
        bytes_read != sizeof(text)) {
        return {};
    }
    return ReadBoundedCString(text);
}

std::uint32_t* __fastcall Hook_AudioSystemPlayMusic(
    void* const self,
    void*,
    std::uint32_t* const result_out,
    const char* const resource_arg,
    const int streaming) {
    auto& state = GetRuntimeState();
    state.IncrementHookCall(HookId::audio_system_play_music);

    const auto resource = ReadBoundedCString(resource_arg);
    std::uint32_t* result = result_out;
    if (g_original_audio_system_play_sample) {
        result = g_original_audio_system_play_sample(
            self, result_out, resource_arg, streaming);
    } else {
        state.SetHookError(
            HookId::audio_system_play_music,
            "original AudioSystem::PlayMusic trampoline is null");
        return result;
    }

    const auto* dialogue = DialogueVolumeProvider();
    if (dialogue && dialogue->is_voice(resource.c_str())) {
        const bool success = result_out && *result_out != 0;
        const bool gi_talk_request = IsGiTalkVoiceRequestActive();
        bool volume_applied = false;
        std::string volume_error;
        const float multiplier = state.GetGiTalkVolume();
        if (gi_talk_request) {
            if (success) {
                g_last_gi_talk_audio_manager.store(self, std::memory_order_release);
                g_last_gi_talk_sample_id.store(*result_out, std::memory_order_release);
                volume_applied = ApplyVolumeToSample(
                    self, *result_out, multiplier, &volume_error);
            } else {
                g_last_gi_talk_sample_id.store(0, std::memory_order_release);
                volume_error = "AudioSample creation failed";
            }
            std::ostringstream summary;
            summary << "voice_key=" << ResourceStem(resource)
                    << " multiplier=" << multiplier;
            if (!volume_applied) {
                summary << " error=" << volume_error;
            }
            state.SetGiTalkVolumeApplied(volume_applied, summary.str());
        }
        std::ostringstream out;
        out
            << "hook=audio_system_play_music media=voice event=open"
            << " voice_key=" << ResourceStem(resource)
            << " success=" << (success ? 1 : 0)
            << " gi_talk_request=" << (gi_talk_request ? 1 : 0)
            << " volume_multiplier=" << multiplier
            << " volume_applied=" << (volume_applied ? 1 : 0);
        if (!volume_error.empty()) {
            out << " volume_error=" << volume_error;
        }
        out
            << " resource=" << resource;
        AppendCriticalHookEventLog(out.str());
    }
    state.ClearHookError(HookId::audio_system_play_music);
    return result;
}

int __cdecl Hook_GiPlayMovie(void* const resource_arg) {
    auto& state = GetRuntimeState();
    state.IncrementHookCall(HookId::gi_play_movie);
    const auto resource = ReadGameStringArg(resource_arg);
    std::ostringstream out;
    out
        << "hook=gi_play_movie media=bink event=request"
        << " resource=" << (resource.empty() ? "unknown" : resource);
    AppendCriticalHookEventLog(out.str());

    if (!g_original_gi_play_movie) {
        state.SetHookError(
            HookId::gi_play_movie,
            "original giPlayMovie trampoline is null");
        return 0;
    }
    const int result = g_original_gi_play_movie(resource_arg);
    state.ClearHookError(HookId::gi_play_movie);
    return result;
}

// Bink 1 uses the ANSI filename API. Never silently substitute characters in a
// MOD path; use an existing 8.3 name if available, otherwise fall back.
std::string BinkAnsiPath(const std::filesystem::path& path) {
    auto convert = [](const std::wstring& wide) -> std::string {
        if (wide.empty() || wide.starts_with(L"\\\\?\\")) return {};
        const bool utf8 = GetACP() == CP_UTF8;
        const DWORD flags = utf8 ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS;
        BOOL used_default = FALSE;
        BOOL* const default_ptr = utf8 ? nullptr : &used_default;
        const int count = WideCharToMultiByte(CP_ACP, flags,
            wide.c_str(), -1, nullptr, 0, nullptr, default_ptr);
        if (count <= 1 || count > MAX_PATH || used_default) return {};
        std::string result(static_cast<std::size_t>(count), '\0');
        used_default = FALSE;
        if (!WideCharToMultiByte(CP_ACP, flags, wide.c_str(), -1,
            result.data(), count, nullptr, default_ptr) || used_default) return {};
        result.pop_back();
        return result;
    };
    if (auto result = convert(path.wstring()); !result.empty()) return result;
    const DWORD count = GetShortPathNameW(path.c_str(), nullptr, 0);
    if (!count) return {};
    std::wstring short_path(count, L'\0');
    const DWORD written = GetShortPathNameW(path.c_str(), short_path.data(), count);
    if (!written || written >= count) return {};
    short_path.resize(written);
    return convert(short_path);
}

std::string LogPath(const std::filesystem::path& path) {
    const auto value = path.u8string();
    return std::string(reinterpret_cast<const char*>(value.data()), value.size());
}

char __fastcall Hook_BinkPlayerOpenFile(void* const self, void*,
                                        const char* const requested_arg, const char fit) {
    auto& state = GetRuntimeState();
    state.IncrementHookCall(HookId::bink_player_open_file);
    if (!g_original_bink_player_open_file) {
        state.SetHookError(HookId::bink_player_open_file, "original video open trampoline is null");
        return 0;
    }
    const std::string requested = ReadBoundedCString(requested_arg);
    const auto key = NormalizeBinkResourcePath(requested);
    const auto mode = state.GetHookMode(HookId::bink_player_open_file);
    const auto candidate = IsModSession() && key && IsLooseFileOverlayActiveMode(mode)
        ? ResolveModResource(key->generic_string(), false) : std::nullopt;
    const char* outcome = "not_found";
    if (candidate) {
        std::error_code ec;
        const auto ansi = BinkAnsiPath(*candidate);
        const auto base = state.MainModuleBase();
        if (!std::filesystem::is_regular_file(*candidate, ec) || ec) outcome = "missing_file";
        else if (ansi.empty()) outcome = "unrepresentable_path";
        else if (!base) outcome = "runtime_unavailable";
        else {
            const auto audio = reinterpret_cast<AudioManagerGetInstanceFn>(
                ida::ResolveRuntimeAddress(base, ida::kAudioManagerGetInstance));
            const auto open = reinterpret_cast<BinkPlayerOpenVideoFn>(
                ida::ResolveRuntimeAddress(base, ida::kBinkPlayerOpenVideo));
            const auto parameters = reinterpret_cast<BinkPlayerSetVideoParametersFn>(
                ida::ResolveRuntimeAddress(base, ida::kBinkPlayerSetVideoParameters));
            const auto* volume = audio();
            if (!volume) outcome = "audio_unavailable";
            else if (open(static_cast<unsigned char*>(self) + 4, ansi.c_str(), *volume, 0)) {
                parameters(self, fit);
                std::ostringstream log;
                log << "hook=bink_player_open_file media=bink event=override input=" << requested
                    << " provider=" << LogPath(*candidate) << " fallback=0 success=1";
                AppendCriticalHookEventLog(log.str());
                state.ClearHookError(HookId::bink_player_open_file);
                return 1;
            } else outcome = "bink_open_failed";
        }
    }
    const char result = g_original_bink_player_open_file(self, requested_arg, fit);
    std::ostringstream log;
    log << "hook=bink_player_open_file media=bink event=original input=" << requested
        << " outcome=" << outcome << " fallback=1 success=" << (result ? 1 : 0);
    if (candidate) log << " provider=" << LogPath(*candidate);
    AppendCriticalHookEventLog(log.str());
    state.ClearHookError(HookId::bink_player_open_file);
    return result;
}

char __fastcall Hook_BinkPlayerOpenVideo(
    void* const self,
    void*,
    const char* const resource_arg,
    const float volume,
    const char fit_to_screen) {
    auto& state = GetRuntimeState();
    state.IncrementHookCall(HookId::bink_player_open_video);
    const auto resource = fit_to_screen ? std::string("<package_handle>") : ReadBoundedCString(resource_arg);

    if (!g_original_bink_player_open_video) {
        state.SetHookError(
            HookId::bink_player_open_video,
            "original BinkPlayer::OpenVideo trampoline is null");
        return 0;
    }

    const char result = g_original_bink_player_open_video(
        self, resource_arg, volume, fit_to_screen);
    std::ostringstream out;
    out
        << "hook=bink_player_open_video media=bink event=open"
        << " success=" << (result ? 1 : 0)
        << " resource=" << (resource.empty() ? "unknown" : resource);
    AppendCriticalHookEventLog(out.str());
    state.ClearHookError(HookId::bink_player_open_video);
    return result;
}

}  // namespace

// Miles 的 AIL_* 也走 ANSI 文件名；和 Bink 一样，路径转不出 ANSI 时不要静默替换字符，
// 交给调用方回退到原版文件。
std::string MediaAnsiPath(const std::filesystem::path& path) {
    return BinkAnsiPath(path);
}

ScopedGiTalkVoiceRequest::ScopedGiTalkVoiceRequest() noexcept {
    ++g_gi_talk_voice_request_depth;
}

ScopedGiTalkVoiceRequest::~ScopedGiTalkVoiceRequest() {
    if (g_gi_talk_voice_request_depth != 0) {
        --g_gi_talk_voice_request_depth;
    }
}

bool IsGiTalkVoiceRequestActive() noexcept {
    return g_gi_talk_voice_request_depth != 0;
}

bool PlayDialogueVoiceSample(const std::string& voice_id) {
    if (voice_id.empty()) return false;
    auto& state = GetRuntimeState();
    const auto base = state.MainModuleBase();
    if (!base) return false;
    const auto get_audio = reinterpret_cast<AudioManagerGetInstanceFn>(
        ida::ResolveRuntimeAddress(base, ida::kAudioManagerGetInstance));
    const auto play = reinterpret_cast<AudioSystemPlaySampleFn>(
        ida::ResolveRuntimeAddress(base, ida::kAudioSystemPlayMusic));
    if (!get_audio || !play) return false;
    void* const audio = static_cast<void*>(get_audio());
    if (!audio) return false;
    const std::string resource = "gamedata\\PALSound\\" + voice_id + ".mp3";
    std::uint32_t sample_id = 0;
    // Keep the same request scope as a giTalk voice so an enabled dialogue volume
    // provider applies its multiplier and logs the open consistently.
    ScopedGiTalkVoiceRequest request;
    play(audio, &sample_id, resource.c_str(), 1);
    return sample_id != 0;
}

bool RefreshActiveGiTalkVoiceVolume(std::string* const error) {
    const auto sample_id = g_last_gi_talk_sample_id.load(std::memory_order_acquire);
    void* const audio_manager =
        g_last_gi_talk_audio_manager.load(std::memory_order_acquire);
    auto& state = GetRuntimeState();
    const float multiplier = state.GetGiTalkVolume();
    if (!audio_manager || sample_id == 0) {
        state.SetGiTalkVolumeApplied(false, "waiting for next giTalk voice");
        if (error) {
            *error = "no active giTalk voice";
        }
        return false;
    }

    std::string apply_error;
    const bool applied = ApplyVolumeToSample(
        audio_manager, sample_id, multiplier, &apply_error);
    std::ostringstream summary;
    if (applied) {
        summary << "active_voice_id=" << sample_id
                << " multiplier=" << multiplier;
    } else {
        g_last_gi_talk_sample_id.store(0, std::memory_order_release);
        summary << "waiting for next giTalk voice";
    }
    state.SetGiTalkVolumeApplied(applied, summary.str());
    if (error) {
        *error = apply_error;
    }
    return applied;
}

void* GetMediaObservationReplacementForHook(const HookId id) {
    switch (id) {
    case HookId::audio_system_play_music:
        return reinterpret_cast<void*>(&Hook_AudioSystemPlayMusic);
    case HookId::gi_play_movie:
        return reinterpret_cast<void*>(&Hook_GiPlayMovie);
    case HookId::bink_player_open_file:
        return reinterpret_cast<void*>(&Hook_BinkPlayerOpenFile);
    case HookId::bink_player_open_video:
        return reinterpret_cast<void*>(&Hook_BinkPlayerOpenVideo);
    default:
        return nullptr;
    }
}

void SetMediaObservationOriginalTrampoline(const HookId id, void* const trampoline) {
    switch (id) {
    case HookId::audio_system_play_music:
        g_original_audio_system_play_sample =
            reinterpret_cast<AudioSystemPlaySampleFn>(trampoline);
        break;
    case HookId::gi_play_movie:
        g_original_gi_play_movie = reinterpret_cast<GiPlayMovieFn>(trampoline);
        break;
    case HookId::bink_player_open_file:
        g_original_bink_player_open_file = reinterpret_cast<BinkPlayerOpenFileFn>(trampoline);
        break;
    case HookId::bink_player_open_video:
        g_original_bink_player_open_video =
            reinterpret_cast<BinkPlayerOpenVideoFn>(trampoline);
        break;
    default:
        break;
    }
}

}  // namespace pal4::inject
