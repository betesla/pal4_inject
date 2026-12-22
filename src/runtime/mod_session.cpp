#include "mod_session.h"

#include <algorithm>
#include <atomic>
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
#include "feature_providers.h"
#include "laa_shader_name_fix.h"
#include "legacy_mod_adapters.h"
#include "mod_overlay.h"
#include "pal4inject/mod_runtime_check.h"
#include "pal4inject/database_merge.h"
#include "pal4inject/loose_file_overlay.h"
#include "pal4inject/hook_inventory.h"
#include "pal4inject/host_display_settings.h"
#include "pal4inject/runtime_paths.h"
#include "pal4mods/host.h"
#include "runtime_state.h"

namespace pal4::inject {
namespace fs = std::filesystem;
namespace {

// The published Win32 v1 prefixes are used by already-built plugins.
static_assert(sizeof(void*) != 4 || PAL4_MOD_HOST_V1_BASE_SIZE == 28);
static_assert(sizeof(void*) != 4 || PAL4_MOD_HOST_V1_FEATURE_SIZE == 32);
static_assert(sizeof(void*) != 4 || PAL4_MOD_EVENT_V1_BASE_SIZE == 28);

struct Listener {
    std::uint32_t event;
    std::uint32_t phase;
    Pal4ModCallbackV1 callback;
    void* userdata;
};

struct ModSession;

struct NativePlugin {
    mods::Installed* mod = nullptr;
    ModSession* session = nullptr;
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
    HostDisplaySettings display;
    std::string profile;
    std::vector<mods::Installed> mods;
    std::vector<std::unique_ptr<NativePlugin>> native;
    std::set<std::string, std::less<>> features;
    std::set<std::string> claims;
    std::set<HookId> required_hooks;
    std::map<std::wstring, fs::path, std::less<>> resources;
    std::vector<ModDatabaseSource> database_sources;
    std::set<std::string_view, std::less<>> active_ids;
    std::atomic<bool> activation_complete{false};
    std::atomic<bool> bootstrap_dispatched{false};
    std::atomic<DWORD> input_thread{0};
    bool safe = false;
};

ModSession* g_session = nullptr;

constexpr std::string_view kScriptQueryProfile = "pal4_rw_11";

struct ScriptObjectName {
    std::uint32_t reserved;
    const char* text;
};

using ScriptObjectVisibleFn = bool (__cdecl*)(const ScriptObjectName*);
ScriptObjectVisibleFn g_original_script_object_visible = nullptr;

bool __cdecl HookScriptObjectVisible(const ScriptObjectName* name) {
    // The original native callback reads the script string pointer at +4.
    const char* text = name ? name->text : nullptr;
    constexpr char prefix[] = "P4M:";
    if (text && std::strncmp(text, prefix, sizeof(prefix) - 1) == 0) {
        const std::string_view key(text);
        if (std::all_of(key.begin(), key.end(), [](unsigned char c) {
            return c >= 0x20 && c <= 0x7E;
        })) {
            GetRuntimeState().IncrementHookCall(HookId::script_query);
            return DispatchModEvent(PAL4_MOD_EVENT_SCRIPT_QUERY, PAL4_MOD_BEFORE, 0, 0, nullptr, text);
        }
    }
    return g_original_script_object_visible && g_original_script_object_visible(name);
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

bool SupportsEventPhase(std::uint32_t event, std::uint32_t phase) {
    if (event == PAL4_MOD_EVENT_SESSION_READY) return phase == PAL4_MOD_AFTER;
    if (event == PAL4_MOD_EVENT_SKELETON_POSE || event == PAL4_MOD_EVENT_SKIN_MESH) return phase == PAL4_MOD_BEFORE;
    if (event == PAL4_MOD_EVENT_BOOTSTRAP || event == PAL4_MOD_EVENT_SCRIPT_QUERY) {
        return phase == PAL4_MOD_BEFORE;
    }
    return event >= PAL4_MOD_EVENT_FRAME && event <= PAL4_MOD_EVENT_UI_LAYOUT &&
           (phase == PAL4_MOD_BEFORE || phase == PAL4_MOD_AFTER);
}

std::int32_t PAL4_MOD_CALL Subscribe(void* data, std::uint32_t event, std::uint32_t phase,
                                    Pal4ModCallbackV1 callback, void* userdata) {
    auto& plugin = *static_cast<NativePlugin*>(data);
    if (!plugin.registering || !callback || !SupportsEventPhase(event, phase) ||
        (event == PAL4_MOD_EVENT_SCRIPT_QUERY && plugin.session->profile != kScriptQueryProfile) ||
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

std::int32_t PAL4_MOD_CALL IsModActive(void* data, const char* id) {
    const auto& session = *static_cast<const NativePlugin*>(data)->session;
    return id && session.activation_complete.load(std::memory_order_acquire) &&
           session.active_ids.contains(id);
}

bool Dispatch(const Pal4ModEventV1& event, std::string_view target = {}) {
    // The loader appends successful registrations in Store::Active order.
    // Keep the same player priority for each event phase.
    for (const auto& plugin : g_session->native) {
        if (!target.empty() && plugin->mod->manifest.id != target) {
            continue;
        }
        for (const auto& listener : plugin->listeners) {
            if (listener.event == event.event_id && listener.phase == event.phase) {
                try {
                    const auto result = listener.callback(listener.userdata, &event);
                    if (result && event.phase == PAL4_MOD_BEFORE &&
                        (event.event_id == PAL4_MOD_EVENT_KEY || event.event_id == PAL4_MOD_EVENT_SETTING ||
                         event.event_id == PAL4_MOD_EVENT_SCRIPT_QUERY)) {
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
        if (!g_session->active_ids.contains(id) || mod == g_session->mods.end() ||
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
                             0, 0, key_text.c_str(), json.c_str(), nullptr};
        if (live && Dispatch(event, id)) {
            error = "The MOD rejected this setting.";
            return false;
        }
        LegacyModSettingChange legacy_change(mod->manifest, key);
        if (live && !legacy_change.Prepare(value, error)) return false;
        next[key_text] = value;
        store.WriteSettings(id, next);
        if (!live) {
            return true;
        }
        mod->settings[key_text] = value;
        legacy_change.Commit(value);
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
    if (!plugin.registering || plugin.feature_interface ||
        (plugin.mod->manifest.kind != "official" &&
         !(plugin.mod->manifest.kind == "native" && plugin.mod->manifest.feature == "widescreen")) ||
        id != FeatureInterfaceId(plugin.mod->manifest.feature) || !IsFeatureInterfaceValid(id, table, size)) {
        return 0;
    }
    plugin.feature_interface = table;
    return 1;
}

bool LoadNative(mods::Installed& mod, std::uint32_t feature_id) {
    const auto directory = mod.directory;
    const auto entry = fs::absolute(directory / PathFromUtf8(mod.manifest.entry));
    const auto runtime = EvaluateNativeDllRuntime(entry);
    if (runtime.unsafe) {
        // A native MOD built with MSVC 14.40+ headers stores static std::mutex as
        // zero-initialized data and calls _Mtx_lock directly. An older system
        // msvcp140.dll interprets that storage with the pre-14.40 layout and crashes
        // on the first dialogue. Refuse to load instead of letting the game fault.
        const std::string runtime_version = runtime.runtime.version.empty()
            ? (runtime.runtime.found ? "unknown" : "unavailable")
            : runtime.runtime.version;
        const std::string runtime_path = runtime.runtime.path.empty()
            ? "unavailable"
            : runtime.runtime.path;
        Log("mod_runtime_warning id=" + mod.manifest.id + " version=" +
            mod.manifest.version + " msvcp140=" + runtime_version + " path=" +
            runtime_path + " need=>=14.40 constexpr_mutex=" +
            (runtime.imports_constexpr_mutex ? "1" : "0"));
        Log("mod_load_error id=" + mod.manifest.id + " version=" + mod.manifest.version +
            " reason=old_vc_runtime msvcp140=" + runtime_version +
            " message=install the latest Microsoft Visual C++ 2015-2022 Redistributable (x86)");
        return false;
    }
    const HMODULE dll = LoadLibraryExW(entry.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) {
        Log("mod_load_failed id=" + mod.manifest.id + " version=" + mod.manifest.version + " win32=" + std::to_string(GetLastError()));
        return false;
    }
    auto plugin = std::make_unique<NativePlugin>();
    plugin->mod = &mod;
    plugin->session = g_session;
    plugin->library = dll;
    plugin->host = {sizeof(Pal4ModHostV1), PAL4_MOD_ABI_VERSION, plugin.get(),
        &PluginLog, &Claim, &Subscribe, &GetSetting, &OfferFeature, &IsModActive};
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
        const auto* profile = mods::IdentifyRunningGame(exe);
        if (!profile) {
            Log("mod_host_passthrough unknown_game_build");
            return false;
        }
        auto session = std::make_unique<ModSession>();
        session->profile = profile->id;
        session->system_d3d9 = system_d3d9;
        session->root = exe.parent_path();
        session->display = LoadHostDisplaySettings(session->root);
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
        " laa=" + std::to_string(profile->large_address_aware) +
        " safe=" + std::to_string(g_session->safe) +
        " pid=" + std::to_string(GetCurrentProcessId()));
        const auto host_runtime = QueryMsvcp140Runtime();
        const std::string host_runtime_version = host_runtime.version.empty()
            ? (host_runtime.found ? "unknown" : "unavailable")
            : host_runtime.version;
        const std::string host_runtime_path = host_runtime.path.empty()
            ? "unavailable"
            : host_runtime.path;
        Log("host_runtime msvcp140=" + host_runtime_version + " path=" + host_runtime_path +
            " loaded=" + (GetModuleHandleW(L"msvcp140.dll") ? "1" : "0") +
            " need_for_dynamic_crt=>=14.40.33807.0");
        // Host compatibility fix, independent of installed MODs and safe mode.
        if (profile->large_address_aware) {
            const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
            Log(InstallLaaShaderNameFix(base) ? "laa_shader_name_fix=installed"
                                              : "laa_shader_name_fix=unavailable");
        }
        std::map<std::string_view, mods::Installed*, std::less<>> candidates;
        for (auto& mod : g_session->mods) candidates.emplace(mod.manifest.id, &mod);
        std::set<std::string_view> attempted;
        const auto activate = [&](auto&& self, mods::Installed& mod) -> bool {
            const auto& id = mod.manifest.id;
            if (!attempted.insert(id).second) return g_session->active_ids.contains(id);
            for (const auto& dependency : mod.manifest.dependencies) {
                const auto entry = candidates.find(dependency.id);
                if (entry == candidates.end() || !self(self, *entry->second)) {
                    Log("mod_dependency_failed id=" + id + " dependency=" + dependency.id);
                    return false;
                }
            }
            const bool official = mod.manifest.kind == "official";
            const auto feature_id = FeatureInterfaceId(mod.manifest.feature);
            std::span<const HookId> required;
            if (mod.manifest.required_hooks) {
                required = *mod.manifest.required_hooks;
            } else if (official) {
                const auto legacy = LegacyOfficialHooks(mod.manifest.feature);
                if (!legacy) {
                    Log("mod_registration_failed id=" + mod.manifest.id + " version=" +
                        mod.manifest.version + " reason=package_upgrade_required");
                    return false;
                }
                required = *legacy;
            }
            mod.settings = mods::ResolvePanelValues(mod.manifest.panel, mod.settings);
            if (!mod.manifest.entry.empty() && !LoadNative(mod, feature_id)) {
                return false;
            }
            if (feature_id) {
                g_session->features.insert(mod.manifest.feature);
            }
            g_session->required_hooks.insert(required.begin(), required.end());
            g_session->active_ids.insert(id);
            return true;
        };
        for (auto& mod : g_session->mods) activate(activate, mod);
        // Registration follows dependencies; dispatch and resource overrides follow player priority.
        std::sort(g_session->native.begin(), g_session->native.end(), [](const auto& a, const auto& b) {
            return a->mod < b->mod;  // Both point into the same priority-ordered mods vector.
        });
        std::vector<ModOverlayEntry> entries;
        for (const auto& mod : g_session->mods) {
            if (!g_session->active_ids.contains(mod.manifest.id)) continue;
            for (const auto& file : mod.manifest.files) {
                if (file.path.starts_with("gamedata/")) {
                    const auto path = PathFromUtf8(file.path);
                    const auto key = ResourceKey(path);
                    const auto installed = mod.directory / path;
                    g_session->resources.try_emplace(key, installed);
                    if (key == kPal4DatabasePath) {
                        g_session->database_sources.push_back({mod.manifest.id, installed});
                    }
                }
            }
            entries.push_back({mod.manifest.id, mod.manifest.name, mod.manifest.panel, mod.settings});
        }
        ConfigureModOverlay(std::move(entries), &ApplySetting);
        g_session->activation_complete.store(true, std::memory_order_release);
        return true;
    } catch (...) {
        if (g_session) {
            // Registration can have installed native hooks. Keep successful
            // plugins and publish the portion of the order that completed.
            g_session->activation_complete.store(true, std::memory_order_release);
        }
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
            if (mod.manifest.feature == feature && g_session->active_ids.contains(mod.manifest.id)) {
                return mod.directory;
            }
        }
    }
    return {};
}

bool ModSessionHasListeners(std::uint32_t id) noexcept {
    if (!g_session || !g_session->activation_complete.load(std::memory_order_acquire)) return false;
    return std::any_of(g_session->native.begin(), g_session->native.end(), [id](const auto& plugin) {
        return std::any_of(plugin->listeners.begin(), plugin->listeners.end(),
            [id](const Listener& listener) { return listener.event == id; });
    });
}

bool DispatchModEvent(std::uint32_t id, std::uint32_t phase, std::int32_t code, std::int32_t value,
                      const void* payload, const char* key) noexcept {
    if (!g_session || !g_session->activation_complete.load(std::memory_order_acquire) ||
        id == PAL4_MOD_EVENT_SESSION_READY || !SupportsEventPhase(id, phase)) {
        return false;
    }
    try {
        if (id == PAL4_MOD_EVENT_BOOTSTRAP &&
            g_session->bootstrap_dispatched.exchange(true, std::memory_order_relaxed)) return false;

        if (id == PAL4_MOD_EVENT_FRAME && phase == PAL4_MOD_BEFORE) {
            DWORD unbound = 0;
            if (g_session->input_thread.compare_exchange_strong(unbound, GetCurrentThreadId())) {
                Dispatch({sizeof(Pal4ModEventV1), PAL4_MOD_EVENT_SESSION_READY,
                          PAL4_MOD_AFTER, 0, 0, nullptr, nullptr, nullptr});
            }
        }
        if (id == PAL4_MOD_EVENT_UI_LAYOUT &&
            (!payload || g_session->input_thread.load() != GetCurrentThreadId())) return false;

        return Dispatch({sizeof(Pal4ModEventV1), id, phase, code, value, key, nullptr, payload});
    } catch (...) {
        return false;
    }
}

void* ScriptQueryEntry() noexcept {
    return reinterpret_cast<void*>(&HookScriptObjectVisible);
}

void SetScriptQueryOriginal(void* trampoline) noexcept {
    g_original_script_object_visible = reinterpret_cast<ScriptObjectVisibleFn>(trampoline);
}

void RecordModPhase(std::string_view phase) {
    if (g_session) {
        try { Log("mod_phase=" + std::string(phase)); } catch (...) {}
    }
}

std::optional<fs::path> ResolveModResource(
    std::string_view resource, bool text_script, bool* is_pal4_database) {
    if (is_pal4_database) *is_pal4_database = false;
    const auto normalized = NormalizeLooseResourcePath(resource);
    if (!g_session || !normalized) {
        return std::nullopt;
    }
    auto relative = *normalized;
    if (text_script && ResourceKey(relative.extension()) == L".csb") {
        relative.replace_extension(L".cs");
    }
    const auto key = ResourceKey(relative);
    if (is_pal4_database) *is_pal4_database = key == kPal4DatabasePath;
    const auto found = g_session->resources.find(key);
    return found == g_session->resources.end() ? std::nullopt : std::optional<fs::path>(found->second);
}

std::vector<fs::path> FindModResources(const std::string_view directory,
                                       const std::string_view extension) {
    std::vector<fs::path> result;
    if (!g_session) return result;
    auto prefix = ResourceKey(PathFromUtf8(directory));
    if (!prefix.empty() && prefix.back() != L'/' && prefix.back() != L'\\') prefix.push_back(L'/');
    const auto suffix = ResourceKey(PathFromUtf8(extension));
    for (const auto& [key, path] : g_session->resources) {
        if (key.size() <= prefix.size() || key.compare(0, prefix.size(), prefix) != 0) continue;
        if (key.size() < suffix.size() ||
            key.compare(key.size() - suffix.size(), suffix.size(), suffix) != 0) {
            continue;
        }
        result.push_back(path);
    }
    return result;
}

std::span<const ModDatabaseSource> ModDatabaseSources() noexcept {
    if (!g_session || !g_session->activation_complete.load(std::memory_order_acquire)) return {};
    return g_session->database_sources;
}

bool SaveModSetting(std::string_view id, std::string_view key, std::string_view value_json,
                    std::string& error) {
    if (!g_session || !g_session->active_ids.contains(id)) {
        error = "The MOD is not active.";
        return false;
    }
    const auto value = nlohmann::json::parse(value_json, nullptr, false);
    if (value.is_discarded()) {
        error = "The MOD setting is not valid JSON.";
        return false;
    }
    if (!ApplySetting(id, key, value, error)) return false;
    RefreshModOverlaySetting(id, key, value);
    return true;
}

void PrepareModPreferences(InjectPersistedSettings& settings) {
    if (!g_session) {
        return;
    }
    settings = {};
    settings.gamepad_enabled = GamepadProvider() != nullptr;
    settings.borderless_window = g_session->display.borderless;
    settings.borderless_monitor = g_session->display.monitor;
    settings.vr.enabled = SteamVrProvider() != nullptr;
    for (const auto& mod : g_session->mods) {
        if (g_session->active_ids.contains(mod.manifest.id)) PrepareLegacyModSettings(mod, settings);
    }
    for (const auto& descriptor : BuildHookInventorySkeleton()) {
        auto mode = ModSessionNeedsHook(descriptor.id) ? descriptor.mode : HookMode::observe_only;
        if (descriptor.id == HookId::handle_ui_message && !ModSessionNeedsHook(HookId::process_ui_event)) {
            mode = HookMode::observe_only;
        }
        settings.hooks.push_back({descriptor.id, mode, descriptor.mode, false});
    }
}

bool ModSessionNeedsHook(HookId id) noexcept {
    if (id == HookId::script_query) {
        return g_session && g_session->profile == kScriptQueryProfile &&
            ModSessionHasListeners(PAL4_MOD_EVENT_SCRIPT_QUERY);
    }
    if (!g_session || g_session->required_hooks.contains(id)) return true;
    switch (id) {
    case HookId::gi_talk:
    case HookId::dialogue_text_show: {
        // Dialogue-voice lookup tables are consulted by the giTalk hook and by the
        // dialogue-text hook (random town NPC chatter goes through giRandTalk, which
        // never calls giTalk), so both must be installed whenever any active MOD
        // ships gamedata/dialogue_voice/*.tsv.
        for (const auto& entry : g_session->resources) {
            const auto& key = entry.first;
            if (key.starts_with(L"gamedata/dialogue_voice/") && key.ends_with(L".tsv")) {
                return true;
            }
        }
        return false;
    }
    case HookId::process_inputs:
    case HookId::handle_ui_message:
    case HookId::vr_show_raster:
    case HookId::vr_device_release:
        return true;
    case HookId::d3d9_set_present_parameters:
        return g_session->display.borderless;
    case HookId::skin_mesh:
        return ModSessionHasListeners(PAL4_MOD_EVENT_SKIN_MESH);
    case HookId::skeleton_pose:
        return ModSessionHasListeners(PAL4_MOD_EVENT_SKELETON_POSE);
    case HookId::bink_player_open_file:
        return std::any_of(g_session->resources.begin(), g_session->resources.end(), [](const auto& resource) {
            constexpr std::wstring_view directory = L"gamedata/video/";
            const auto& key = resource.first;
            return key.starts_with(directory) && key.ends_with(L".bik") &&
                key.size() > directory.size() + 4 && key.find(L'/', directory.size()) == key.npos;
        });
    case HookId::loose_file_overlay:
    case HookId::loose_file_exists:
    case HookId::loose_text_script_overlay:
        return !g_session->resources.empty();
    default:
        return false;
    }
}

}  // namespace pal4::inject
