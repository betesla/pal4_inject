#include "../legacy_features.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>

#include <Windows.h>

#include <pal4inject/dialogue_voice_volume.h>
#include <pal4mods/dialogue_settings.h>

namespace pal4::inject {
namespace {

using AudioSampleSetVolumeFn = int (__thiscall*)(void*);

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

bool IsExecutableAddress(const void* const address) {
    MEMORY_BASIC_INFORMATION info{};
    if (!address || VirtualQuery(address, &info, sizeof(info)) != sizeof(info) ||
        info.State != MEM_COMMIT || (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) {
        return false;
    }
    const DWORD protection = info.Protect & 0xFFU;
    return protection == PAGE_EXECUTE || protection == PAGE_EXECUTE_READ ||
        protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
}

bool ApplyGiTalkVolumeToSample(
    void* const audio_manager,
    const std::uint32_t sample_id,
    const float multiplier,
    std::string* const error) {
    // AudioSystem+0x30 is the vector object; its begin/end fields are +4/+8.
    constexpr std::size_t kActiveSamplesBeginOffset = 52;
    constexpr std::size_t kActiveSamplesEndOffset = 56;
    constexpr std::size_t kSampleIdOffset = 4;
    constexpr std::size_t kSampleVolumeMultiplierOffset = 20;
    constexpr std::size_t kSetVolumeVtableIndex = 11;
    constexpr std::size_t kMaxActiveSamples = 4096;

    std::uintptr_t begin = 0;
    std::uintptr_t end = 0;
    const auto* const manager_bytes = static_cast<const unsigned char*>(audio_manager);
    if (!ReadCurrentProcessValue(manager_bytes + kActiveSamplesBeginOffset, &begin) ||
        !ReadCurrentProcessValue(manager_bytes + kActiveSamplesEndOffset, &end) ||
        begin == 0 || end < begin || (end - begin) % sizeof(void*) != 0 ||
        (end - begin) / sizeof(void*) > kMaxActiveSamples) {
        if (error) {
            *error = "invalid active AudioSample vector";
        }
        return false;
    }

    for (std::uintptr_t cursor = begin; cursor < end; cursor += sizeof(void*)) {
        void* sample = nullptr;
        if (!ReadCurrentProcessValue(reinterpret_cast<const void*>(cursor), &sample) || !sample) {
            continue;
        }
        std::uint32_t object_id = 0;
        const auto* const sample_bytes = static_cast<const unsigned char*>(sample);
        if (!ReadCurrentProcessValue(sample_bytes + kSampleIdOffset, &object_id) ||
            object_id != sample_id) {
            continue;
        }

        void** vtable = nullptr;
        if (!ReadCurrentProcessValue(sample, &vtable) || !vtable) {
            if (error) {
                *error = "AudioSample vtable is unreadable";
            }
            return false;
        }
        void* setter_address = nullptr;
        if (!ReadCurrentProcessValue(vtable + kSetVolumeVtableIndex, &setter_address) ||
            !IsExecutableAddress(setter_address)) {
            if (error) {
                *error = "AudioSample::SetVolume slot is invalid";
            }
            return false;
        }

        SIZE_T bytes_written = 0;
        if (!WriteProcessMemory(
                GetCurrentProcess(),
                const_cast<unsigned char*>(sample_bytes) + kSampleVolumeMultiplierOffset,
                &multiplier,
                sizeof(multiplier),
                &bytes_written) ||
            bytes_written != sizeof(multiplier)) {
            if (error) {
                *error = "failed to write AudioSample volume multiplier";
            }
            return false;
        }

        reinterpret_cast<AudioSampleSetVolumeFn>(setter_address)(sample);
        if (error) {
            error->clear();
        }
        return true;
    }

    if (error) {
        *error = "created AudioSample id was not found";
    }
    return false;
}

std::atomic<std::uint32_t> g_volume_percent{100};
std::atomic<ULONGLONG> g_shown_tick{0};
std::atomic<float> g_configured_gain{1.0F};
std::mutex g_voice_mutex;
void* g_voice_audio = nullptr;
std::uint32_t g_voice_sample = 0;

float PAL4_MOD_CALL CurrentGain() {
    return g_configured_gain.load(std::memory_order_relaxed);
}

bool ParseGain(const char* text, float& gain) {
    if (!text) return false;
    float percent = 0.0F;
    const auto* end = text + std::strlen(text);
    const auto parsed = std::from_chars(text, end, percent);
    if (parsed.ec != std::errc{} || parsed.ptr != end ||
        !std::isfinite(percent) || percent < 0.0F || percent > 300.0F) return false;
    gain = percent / 100.0F;
    return true;
}

int32_t PAL4_MOD_CALL OnSetting(void*, const Pal4ModEventV1* event) {
    float gain = 0.0F;
    if (!event || event->struct_size < PAL4_MOD_EVENT_V1_BASE_SIZE || !event->key ||
        std::strcmp(event->key, "volume") != 0 || !ParseGain(event->json, gain)) return 0;
    g_configured_gain.store(gain, std::memory_order_relaxed);
    std::lock_guard lock(g_voice_mutex);
    if (g_voice_audio && g_voice_sample &&
        !ApplyGiTalkVolumeToSample(g_voice_audio, g_voice_sample, gain, nullptr)) {
        g_voice_audio = nullptr;
        g_voice_sample = 0;
    }
    return 0;
}

void PAL4_MOD_CALL ShowOsd(const float volume) noexcept {
    const auto percent = static_cast<std::uint32_t>(
        std::lround(ClampGiTalkVolume(volume) * 100.0F));
    g_volume_percent.store(percent, std::memory_order_relaxed);
    g_shown_tick.store(GetTickCount64(), std::memory_order_release);
}

int32_t PAL4_MOD_CALL SnapshotOsd(float* volume, float* out_opacity) noexcept {
    if (!volume || !out_opacity) {
        return false;
    }
    const ULONGLONG shown_tick = g_shown_tick.load(std::memory_order_acquire);
    if (shown_tick == 0) {
        return false;
    }
    const ULONGLONG now = GetTickCount64();
    const ULONGLONG elapsed = now >= shown_tick ? now - shown_tick : 0;
    const float opacity = ComputeGiTalkVolumeOsdOpacity(elapsed);
    if (opacity <= 0.0F) {
        return false;
    }
    *volume = static_cast<float>(
        g_volume_percent.load(std::memory_order_relaxed)) / 100.0F;
    *out_opacity = opacity;
    return true;
}

int32_t PAL4_MOD_CALL ApplyGain(void* audio, uint32_t sample, float gain, char* error, uint32_t capacity) {
    std::string summary;
    std::lock_guard lock(g_voice_mutex);
    const bool applied = audio && sample != 0 && ApplyGiTalkVolumeToSample(audio, sample, gain, &summary);
    g_voice_audio = applied ? audio : nullptr;
    g_voice_sample = applied ? sample : 0;
    if (error && capacity) {
        const auto count = (std::min)(static_cast<size_t>(capacity - 1), summary.size());
        std::memcpy(error, summary.data(), count);
        error[count] = '\0';
    }
    return applied;
}

int32_t PAL4_MOD_CALL IsVoice(const char* resource) {
    return resource && IsGiTalkVoiceResource(resource);
}

int32_t PAL4_MOD_CALL KeyStep(uint32_t message, uint32_t key, int32_t auto_repeat, int32_t* direction) {
    const auto decision = ResolveGiTalkVolumeHotkey(message, key, auto_repeat != 0);
    if (direction) *direction = decision.step_direction;
    return decision.consume;
}

}  // namespace

bool RegisterDialogueSettings(const Pal4ModHostV1* host) {
    char value[64]{};
    const auto size = host->get_setting(host->context, "volume", value, sizeof(value));
    float gain = 1.0F;
    if (size && size <= sizeof(value)) ParseGain(value, gain);
    g_configured_gain.store(gain, std::memory_order_relaxed);
    return host->subscribe(host->context, PAL4_MOD_EVENT_SETTING, PAL4_MOD_AFTER, OnSetting, nullptr) == 1;
}

const Pal4DialogueVolumeV1& LegacyDialogueImplementation() {
    static const Pal4DialogueSettingsV1 implementation{
        {sizeof(Pal4DialogueSettingsV1), &ApplyGain, &IsVoice, &KeyStep, &StepGiTalkVolume,
         &ShowOsd, &SnapshotOsd}, &CurrentGain,
    };
    return implementation.base;
}

}  // namespace pal4::inject
