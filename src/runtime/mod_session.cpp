#include "mod_session.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "../mods/game_profile.h"
#include "../mods/panel.h"
#include "../mods/store.h"
#include "media_observation_hooks.h"
#include "four_party_combat.h"
#include "feature_providers.h"
#include "mod_overlay.h"
#include "pal4inject/loose_file_overlay.h"
#include "pal4inject/hook_inventory.h"
#include "pal4inject/runtime_paths.h"
#include "pal4mods/host.h"
#include "runtime_preferences.h"
#include "runtime_state.h"

namespace pal4::inject {
namespace fs = std::filesystem;
namespace {

struct Listener {
    std::uint32_t event;
    std::uint32_t phase;
    Pal4ModCallbackV1 callback;
    void* userdata;
};

struct NativePlugin {
    mods::Installed* mod = nullptr;
    Pal4ModHostV1 host{};
    HMODULE library = nullptr;
    bool registering = true;
    bool conflict = false;
    const void* feature_interface = nullptr;
    std::vector<Listener> listeners;
    std::set<std::string> claims;
};

struct ModSession {
    HMODULE system_d3d9 = nullptr;
    fs::path root;
    std::string profile;
    std::vector<mods::Installed> mods;
    std::vector<std::unique_ptr<NativePlugin>> native;
    std::set<std::string, std::less<>> features;
    std::set<std::string> claims;
    std::map<std::wstring, fs::path, std::less<>> resources;
    bool safe = false;
};

ModSession* g_session = nullptr;

template<class T>
T Setting(const mods::Installed& mod, const char* key, T fallback) {
    const auto entry = mod.settings.find(key);
    if (entry == mod.settings.end()) {
        return fallback;
    }
    try {
        return entry->get<T>();
    } catch (const nlohmann::json::exception&) {
        return fallback;
    }
}

fs::path PathFromUtf8(std::string_view text) {
    return fs::path(std::u8string(text.begin(), text.end()));
}

std::wstring ResourceKey(fs::path path) {
    auto key = path.generic_wstring();
    std::transform(key.begin(), key.end(), key.begin(), [](wchar_t c) {
        return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + (L'a' - L'A')) : c;
    });
    return key;
}

void Log(const std::string& text) {
    GetRuntimeState().AppendEventLog(text);
    std::ofstream output(InjectDataDirectory() / "mod_host.log", std::ios::app);
    output << text << '\n';
}

void PAL4_MOD_CALL PluginLog(void* data, std::uint32_t level, const char* message) {
    if (message) {
        auto& plugin = *static_cast<NativePlugin*>(data);
        Log("mod=" + plugin.mod->manifest.id + " level=" + std::to_string(level) + " " + message);
    }
}

std::int32_t PAL4_MOD_CALL Claim(void* data, const char* capability) {
    auto& plugin = *static_cast<NativePlugin*>(data);
    if (!plugin.registering || !capability || !*capability || std::strlen(capability) > 100) {
        return 0;
    }
    const auto& declared = plugin.mod->manifest.claims;
    if (std::find(declared.begin(), declared.end(), capability) == declared.end()) {
        plugin.conflict = true;
        Log("mod_claim_undeclared id=" + plugin.mod->manifest.id + " capability=" + capability);
        return 0;
    }
    if (g_session->claims.contains(capability)) {
        plugin.conflict = true;
        Log("mod_conflict id=" + plugin.mod->manifest.id + " capability=" + capability);
        return 0;
    }
    plugin.claims.insert(capability);
    return 1;
}

std::int32_t PAL4_MOD_CALL Subscribe(void* data, std::uint32_t event, std::uint32_t phase,
                                    Pal4ModCallbackV1 callback, void* userdata) {
    auto& plugin = *static_cast<NativePlugin*>(data);
    if (!plugin.registering || !callback || event < PAL4_MOD_EVENT_FRAME ||
        event > PAL4_MOD_EVENT_RENDER || (phase != PAL4_MOD_BEFORE && phase != PAL4_MOD_AFTER) ||
        plugin.listeners.size() >= 128) {
        return 0;
    }
    plugin.listeners.push_back({event, phase, callback, userdata});
    return 1;
}

std::uint32_t PAL4_MOD_CALL GetSetting(void* data, const char* key, char* buffer, std::uint32_t capacity) {
    if (!key) {
        return 0;
    }
    const auto& settings = static_cast<NativePlugin*>(data)->mod->settings;
    const auto found = settings.find(key);
    if (found == settings.end()) {
        return 0;
    }
    const auto text = found->dump();
    const auto bytes = static_cast<std::uint32_t>(text.size() + 1);
    if (buffer && capacity >= bytes) {
        std::memcpy(buffer, text.c_str(), bytes);
    }
    return bytes;
}

bool Dispatch(const Pal4ModEventV1& event, std::string_view target = {}) {
    for (const auto& plugin : g_session->native) {
        if (!target.empty() && plugin->mod->manifest.id != target) {
            continue;
        }
        for (const auto& listener : plugin->listeners) {
            if (listener.event == event.event_id && listener.phase == event.phase) {
                try {
                    const auto result = listener.callback(listener.userdata, &event);
                    if (result && event.phase == PAL4_MOD_BEFORE &&
                        (event.event_id == PAL4_MOD_EVENT_KEY || event.event_id == PAL4_MOD_EVENT_SETTING)) {
                        return true;
                    }
                } catch (...) {
                    Log("mod_callback_failed id=" + plugin->mod->manifest.id);
                    if (event.event_id == PAL4_MOD_EVENT_SETTING && event.phase == PAL4_MOD_BEFORE) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

bool ApplySetting(std::string_view id, std::string_view key, const nlohmann::json& value, std::string& error) {
    try {
        auto mod = std::find_if(g_session->mods.begin(), g_session->mods.end(),
            [id](const auto& candidate) { return candidate.manifest.id == id; });
        if (mod == g_session->mods.end() ||
            !mods::ValidatePanelValue(mod->manifest.panel, key, value, error)) {
            return false;
        }

        mods::Store store(g_session->root);
        auto next = store.ReadSettings(id);
        if (!next.is_object()) {
            next = nlohmann::json::object();
        }
        const bool live = mods::IsLivePanelField(mod->manifest.panel, key);
        const std::string key_text(key);
        const std::string json = value.dump();
        Pal4ModEventV1 event{sizeof(Pal4ModEventV1), PAL4_MOD_EVENT_SETTING, PAL4_MOD_BEFORE,
                             0, 0, key_text.c_str(), json.c_str()};
        if (live && Dispatch(event, id)) {
            error = "The MOD rejected this setting.";
            return false;
        }
        const bool changing_party = live && mod->manifest.feature == "four_party" && key == "use_four_party";
        const bool old_party = GetRuntimeState().FourPartyCombatEnabled();
        if (changing_party && !ChangeFourPartyCombatMode(value.get<bool>())) {
            error = "The current game build rejected the four-party change.";
            return false;
        }
        next[key_text] = value;
        try {
            store.WriteSettings(id, next);
        } catch (...) {
            if (changing_party) ChangeFourPartyCombatMode(old_party);
            throw;
        }
        if (!live) {
            return true;
        }
        mod->settings[key_text] = value;
        if (mod->manifest.feature == "dialogue_volume" && key == "volume") {
            ApplyGiTalkVolumePreference(value.get<float>() / 100.0F, false, false);
            std::string playback_issue;
            RefreshActiveGiTalkVoiceVolume(&playback_issue);
        }
        event.phase = PAL4_MOD_AFTER;
        Dispatch(event, id);
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

std::int32_t PAL4_MOD_CALL OfferFeature(void* data, std::uint32_t id, const void* table, std::uint32_t size) {
    auto& plugin = *static_cast<NativePlugin*>(data);
    if (!plugin.registering || plugin.feature_interface || plugin.mod->manifest.kind != "official" ||
        id != FeatureInterfaceId(plugin.mod->manifest.feature) || !IsFeatureInterfaceValid(id, table, size)) {
        return 0;
    }
    plugin.feature_interface = table;
    return 1;
}

bool LoadNative(mods::Installed& mod, std::uint32_t feature_id) {
    const auto directory = mod.directory;
    const auto entry = fs::absolute(directory / PathFromUtf8(mod.manifest.entry));
    const HMODULE dll = LoadLibraryExW(entry.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) {
        Log("mod_load_failed id=" + mod.manifest.id + " version=" + mod.manifest.version + " win32=" + std::to_string(GetLastError()));
        return false;
    }
    auto plugin = std::make_unique<NativePlugin>();
    plugin->mod = &mod;
    plugin->library = dll;
    plugin->host = {sizeof(Pal4ModHostV1), PAL4_MOD_ABI_VERSION, plugin.get(),
        &PluginLog, &Claim, &Subscribe, &GetSetting, &OfferFeature};
    const auto registration = reinterpret_cast<Pal4ModRegisterV1>(GetProcAddress(dll, PAL4_MOD_REGISTER_V1));
    bool ok = false;
    try {
        ok = registration && registration(&plugin->host) == 1 && !plugin->conflict;
    } catch (...) {}
    plugin->registering = false;
    if (!ok || (feature_id && !plugin->feature_interface)) {
        FreeLibrary(dll);
        Log("mod_registration_failed id=" + mod.manifest.id + " version=" + mod.manifest.version);
        return false;
    }
    const auto* feature_interface = plugin->feature_interface;
    g_session->claims.insert(plugin->claims.begin(), plugin->claims.end());
    g_session->native.push_back(std::move(plugin));
    if (feature_id) PublishFeatureInterface(feature_id, feature_interface);
    Log("mod_loaded id=" + mod.manifest.id + " version=" + mod.manifest.version);
    return true;
}

}  // namespace

bool StartModSession(HMODULE system_d3d9) noexcept {
    try {
        wchar_t buffer[32768]{};
        const auto len = GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
        if (!system_d3d9 || len == 0 || len >= std::size(buffer)) {
            return false;
        }
        const fs::path exe(std::wstring_view(buffer, len));
        const auto* profile = mods::IdentifyGame(exe);
        if (!profile) {
            Log("mod_host_passthrough unknown_game_build");
            return false;
        }
        auto session = std::make_unique<ModSession>();
        session->profile = profile->id;
        session->system_d3d9 = system_d3d9;
        session->root = exe.parent_path();
        session->safe = fs::exists(InjectDataDirectory() / "disable-mods");
        if (!session->safe) {
            try {
                session->mods = mods::Store(session->root).Active(session->profile);
            } catch (const std::exception& e) {
                Log(std::string("mod_store_error ") + e.what());
            }
        }
        g_session = session.release();
        Log("mod_host_start build=" + g_session->profile +
            " safe=" + std::to_string(g_session->safe));
        std::vector<ModOverlayEntry> entries;
        for (auto& mod : g_session->mods) {
            const bool official = mod.manifest.kind == "official";
            const auto feature_id = official ? FeatureInterfaceId(mod.manifest.feature) : 0;
            mod.settings = mods::ResolvePanelValues(mod.manifest.panel, mod.settings);
            if (feature_id && mod.manifest.entry.empty()) {
                Log("mod_load_failed id=" + mod.manifest.id + " version=" + mod.manifest.version +
                    " reason=adapter_update_required");
                continue;
            }
            if (!mod.manifest.entry.empty() && !LoadNative(mod, feature_id)) {
                continue;
            }
            if (official) {
                g_session->features.insert(mod.manifest.feature);
                if (mod.manifest.entry.empty()) {
                    Log("mod_enabled id=" + mod.manifest.id + " version=" + mod.manifest.version);
                }
            }
            for (const auto& file : mod.manifest.files) {
                if (file.path.starts_with("gamedata/")) {
                    const auto path = PathFromUtf8(file.path);
                    g_session->resources.try_emplace(ResourceKey(path), mod.directory / path);
                }
            }
            entries.push_back({mod.manifest.id, mod.manifest.name, mod.manifest.panel, mod.settings});
        }
        ConfigureModOverlay(std::move(entries), &ApplySetting);
        return true;
    } catch (...) {
        return g_session != nullptr;
    }
}

bool IsModSession() noexcept { return g_session != nullptr; }
HMODULE ModSystemD3d9() noexcept { return g_session ? g_session->system_d3d9 : nullptr; }

bool ModFeatureEnabled(std::string_view feature) noexcept {
    return g_session && g_session->features.contains(feature);
}

fs::path ActiveModDirectory(std::string_view feature) {
    if (g_session) {
        for (const auto& mod : g_session->mods) {
            if (mod.manifest.feature == feature) {
                return mod.directory;
            }
        }
    }
    return {};
}

bool DispatchModEvent(std::uint32_t id, std::uint32_t phase, std::int32_t code, std::int32_t value) noexcept {
    if (!g_session) {
        return false;
    }
    try {
        return Dispatch({sizeof(Pal4ModEventV1), id, phase, code, value, nullptr, nullptr});
    } catch (...) {
        return false;
    }
}

void RecordModPhase(std::string_view phase) {
    if (g_session) {
        try { Log("mod_phase=" + std::string(phase)); } catch (...) {}
    }
}

std::optional<fs::path> ResolveModResource(std::string_view resource, bool text_script) {
    const auto normalized = NormalizeLooseResourcePath(resource);
    if (!g_session || !normalized) {
        return std::nullopt;
    }
    auto relative = *normalized;
    if (text_script && ResourceKey(relative.extension()) == L".csb") {
        relative.replace_extension(L".cs");
    }
    const auto found = g_session->resources.find(ResourceKey(relative));
    return found == g_session->resources.end() ? std::nullopt : std::optional<fs::path>(found->second);
}

bool SaveModFeatureSetting(std::string_view feature, std::string_view key, std::int32_t value,
                           std::string& error) {
    if (!g_session) {
        return false;
    }
    for (const auto& mod : g_session->mods) {
        if (mod.manifest.feature == feature) {
            const nlohmann::json setting = feature == "four_party"
                ? nlohmann::json(value != 0) : nlohmann::json(value);
            if (!ApplySetting(mod.manifest.id, key, setting, error)) {
                return false;
            }
            RefreshModOverlaySetting(mod.manifest.id, key, setting);
            return true;
        }
    }
    error = "The MOD is not active.";
    return false;
}

void PrepareModPreferences(InjectPersistedSettings& settings) {
    if (!g_session) {
        return;
    }
    settings = {};
    settings.gamepad_enabled = ModFeatureEnabled("gamepad");
    settings.borderless_window = ModFeatureEnabled("borderless");
    settings.four_party_combat = ModFeatureEnabled("four_party");
    settings.vr.enabled = ModFeatureEnabled("steamvr");
    for (const auto& mod : g_session->mods) {
        const auto& feature = mod.manifest.feature;
        if (!ModFeatureEnabled(feature)) continue;
        if (feature == "four_party") {
            settings.four_party_combat = Setting(mod, "use_four_party", true);
        } else if (feature == "dialogue_volume") {
            settings.gi_talk_volume = Setting(mod, "volume", 100.0F) / 100.0F;
        } else if (feature == "borderless") {
            settings.borderless_monitor = Setting(mod, "monitor", std::string{});
        } else if (feature == "gamepad") {
            settings.gamepad_modern_controls = Setting(mod, "modern_controls", true);
            settings.gamepad_invert_camera_x = Setting(mod, "invert_camera_x", false);
            settings.gamepad_invert_camera_y = Setting(mod, "invert_camera_y", false);
            settings.gamepad_preserve_free_camera = Setting(mod, "preserve_free_camera", false);
            settings.gamepad_camera_sensitivity = Setting(mod, "camera_sensitivity", 120.0F);
            settings.gamepad_run_threshold = Setting(mod, "run_threshold", 0.62F);
            settings.gamepad_fast_run_threshold = Setting(mod, "fast_run_threshold", 0.88F);
        } else if (feature == "graphics") {
            TryParseMsaaLevel(Setting(mod, "msaa_level", std::string("off")), &settings.msaa_level);
            TryParseBinkScalingMode(Setting(mod, "bink_scaling_mode", std::string("fit")),
                                    &settings.bink_scaling_mode);
        } else if (feature == "steamvr") {
            auto& vr = settings.vr;
            vr.render_scale = Setting(mod, "render_scale", vr.render_scale);
            vr.units_per_meter = Setting(mod, "world_scale", vr.units_per_meter);
            vr.msaa_samples = Setting(mod, "msaa_samples", vr.msaa_samples);
            vr.anisotropy = Setting(mod, "anisotropy", vr.anisotropy);
            vr.panel_distance = Setting(mod, "panel_distance", vr.panel_distance);
            vr.panel_width = Setting(mod, "panel_width", vr.panel_width);
            vr.gpu_transfer = Setting(mod, "gpu_transfer", vr.gpu_transfer);
            vr.max_head_translation = Setting(mod, "max_head_translation", vr.max_head_translation);
            vr.lock_story_camera = Setting(mod, "lock_story_camera", vr.lock_story_camera);
            vr.snap_story_camera = Setting(mod, "snap_story_camera", vr.snap_story_camera);
        }
    }
    for (const auto& descriptor : BuildHookInventorySkeleton()) {
        auto mode = ModSessionNeedsHook(descriptor.id) ? descriptor.mode : HookMode::observe_only;
        if (descriptor.id == HookId::handle_ui_message && !ModFeatureEnabled("gamepad") &&
            !ModFeatureEnabled("widescreen") && !ModFeatureEnabled("four_party") &&
            !ModFeatureEnabled("steamvr")) {
            mode = HookMode::observe_only;
        }
        settings.hooks.push_back({descriptor.id, mode, descriptor.mode, false});
    }
}

bool ModSessionNeedsHook(HookId id) noexcept {
    if (!g_session) {
        return true;
    }
    switch (id) {
    case HookId::process_inputs:
    case HookId::handle_ui_message:
    case HookId::vr_show_raster:
    case HookId::vr_device_release:
        return true;
    case HookId::process_ui_event:
    case HookId::simulate_key_press_and_release:
    case HookId::ui_frame_manager_set_cursor:
    case HookId::player_control_update:
    case HookId::main_camera_tail_follow_update:
    case HookId::flush_main_camera_tail_yaw:
    case HookId::set_camera_mode_script:
        return ModFeatureEnabled("gamepad") || ModFeatureEnabled("steamvr") || ModFeatureEnabled("four_party");
    case HookId::gi_talk:
    case HookId::audio_system_play_music:
        return ModFeatureEnabled("dialogue_volume");
    case HookId::cegui_renderer_constructor_2:
    case HookId::cegui_system_initialize:
    case HookId::load_font_file:
    case HookId::setup_minimap_texture:
    case HookId::combat_console_set_image_position:
    case HookId::combat_console_set_image_position_2:
    case HookId::ui_show_combat_result:
    case HookId::render_text_and_image:
        return ModFeatureEnabled("widescreen");
    case HookId::camera_update_matrix:
        return ModFeatureEnabled("camera_pitch");
    case HookId::d3d9_set_present_parameters:
        return ModFeatureEnabled("graphics") || ModFeatureEnabled("borderless");
    case HookId::gi_play_movie:
    case HookId::bink_player_open_video:
    case HookId::bink_player_update_and_render:
        return ModFeatureEnabled("graphics");
    case HookId::loose_file_overlay:
    case HookId::loose_file_exists:
        return ModFeatureEnabled("gamepatch") || !g_session->resources.empty();
    case HookId::loose_text_script_overlay:
        return ModFeatureEnabled("cs_scripts") || ModFeatureEnabled("gamepatch") || !g_session->resources.empty();
    case HookId::vr_world_draw:
    case HookId::vr_ui_draw:
    case HookId::vr_shutdown:
    case HookId::vr_minimap_draw:
    case HookId::vr_screen_effect_draw:
    case HookId::vr_sampler_state:
    case HookId::vr_camera_task_init:
        return ModFeatureEnabled("steamvr");
    default:
        return false;
    }
}

}  // namespace pal4::inject
