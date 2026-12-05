#include "gamepad_runtime.h"
#include "gamepad_host_bridge.h"
#include "feature_providers.h"
#include "runtime_state.h"
#include <algorithm>
#include <cstring>

namespace pal4::inject {
namespace {
std::uintptr_t MainBase() { return GetRuntimeState().MainModuleBase(); }
void SetMainBase(std::uintptr_t v) { GetRuntimeState().SetMainModuleBase(v); }
bool Logging() { return GetRuntimeState().GamepadLogEnabled(); }
void Log(const char* v, std::size_t n) { GetRuntimeState().AppendEventLog(std::string_view(v, n)); }
void Error(const char* v, std::size_t n) { GetRuntimeState().SetLastError(std::string_view(v, n)); }
bool Modern() { return GetRuntimeState().GamepadModernControls(); }
bool Enabled() { return GetRuntimeState().GamepadEnabled(); }
void Mapping(std::uint8_t* out) {
    const auto mapping = GetRuntimeState().GetGamepadMapping();
    for (std::size_t i = 0; i < kXbox360ButtonCount; ++i)
        out[i] = static_cast<std::uint8_t>(mapping.bindings[i]);
}
std::uint32_t Entry() { return GetRuntimeState().LastPalivEntryObserved(); }
void Connected(bool v) { GetRuntimeState().SetGamepadConnected(v); }
void Context(GamepadInputContext v) { GetRuntimeState().SetGamepadContext(v); }
template<class F>
bool WithError(F&& fn, char* out, std::size_t capacity) {
    std::string error;
    const bool ok = fn(&error);
    if (out && capacity) {
        const auto count = (std::min)(error.size(), capacity - 1);
        std::memcpy(out, error.data(), count);
        out[count] = '\0';
    }
    return ok;
}
bool Cegui(CeguiBindings* o, char* e, std::size_t n) { return WithError([&](std::string* x) { return TryGetCeguiBindings(o, x); }, e, n); }
bool Key(std::uint32_t k, bool up, bool bypass, char* e, std::size_t n, bool* handled) { return WithError([&](std::string* x) { return DispatchSimulatedKey(k, up, bypass, x, handled); }, e, n); }
bool Shell(bool* o, char* e, std::size_t n) { return WithError([&](std::string* x) { return QuerySystemMenuShellVisible(o, x); }, e, n); }
bool Navigation(GamepadNavigationUiState* o, char* e, std::size_t n) { return WithError([&](std::string* x) { return QueryGamepadNavigationUiState(o, x); }, e, n); }
bool CombatNavigation(CombatNavigationUiState* o, char* e, std::size_t n) { return WithError([&](std::string* x) { return QueryCombatNavigationUiState(o, x); }, e, n); }
bool MenuNavigation(GamepadMenuView* o, char* e, std::size_t n) {
    SystemMenuNavigationState state{};
    const bool ok = WithError([&](std::string* x) { return QuerySystemMenuNavigationState(&state, x); }, e, n);
    if (ok && o) {
        std::copy(state.main_pages.begin(), state.main_pages.end(), o->main_pages);
        std::copy(state.sub_pages.begin(), state.sub_pages.end(), o->sub_pages);
        o->current_main_page = state.current_main_page;
        o->has_current_main_page = state.has_current_main_page;
    }
    return ok;
}
bool Standalone(StandaloneGamepadMenuState* o, char* e, std::size_t n) { return WithError([&](std::string* x) { return QueryStandaloneGamepadMenuState(o, x); }, e, n); }
bool CombatAction(CombatActionButton b, char* e, std::size_t n) { return WithError([&](std::string* x) { return TryActivateCombatActionButton(b, x); }, e, n); }
bool RoleSwitch(bool b, char* e, std::size_t n) { return WithError([&](std::string* x) { return TryActivateSystemMenuRoleSwitch(b, x); }, e, n); }
bool TradeSwitch(bool b, char* e, std::size_t n) { return WithError([&](std::string* x) { return TryActivateTradeCategorySwitch(b, x); }, e, n); }
const GamepadHostBridge bridge{
    &MainBase, &SetMainBase, &Logging, &Log, &Error, &Modern, &Enabled, &Mapping, &Entry,
    &Connected, &Context, &Cegui, &Key, &VrEnabled,
    &VrGamepadInputAllowed, &DispatchVrKeyboardInput, &ToggleVrUi, &CycleGamepadCameraDistance,
    &TryConsumeFourPartyGamepadY, &Shell, &Navigation, &CombatNavigation, &MenuNavigation, &Standalone,
    &CombatAction, &RoleSwitch, &TradeSwitch,
};
const GamepadRuntimeExtension* Runtime() {
    const auto* base = GamepadProvider();
    if (!base) return nullptr;
    if (base->struct_size < sizeof(GamepadRuntimeExtension)) {
        static bool reported = false;
        if (!reported) {
            GetRuntimeState().SetLastError("gamepad provider lacks runtime extension; update the MOD");
            reported = true;
        }
        return nullptr;
    }
    const auto* api = reinterpret_cast<const GamepadRuntimeExtension*>(base);
    if (!api->install || !api->tick || !api->modern_state || !api->mouse_activity ||
        !api->refresh_cursor || !api->suppress_cursor) return nullptr;
    static const GamepadRuntimeExtension* installed = nullptr;
    if (installed != api) {
        if (!api->install(&bridge)) return nullptr;
        installed = api;
    }
    return api;
}
}
GamepadOwnedSettings CurrentGamepadSettings() {
    GamepadOwnedSettings settings{};
    if (const auto* api = Runtime(); api && api->settings && api->settings(&settings)) return settings;
    const auto& state = GetRuntimeState();
    settings.modern = state.GamepadModernControls();
    settings.invert_x = state.GamepadInvertCameraX();
    settings.invert_y = state.GamepadInvertCameraY();
    settings.preserve_camera = state.GamepadPreserveFreeCamera();
    settings.sensitivity = state.GamepadCameraSensitivity();
    settings.run_threshold = state.GamepadRunThreshold();
    settings.fast_run_threshold = state.GamepadFastRunThreshold();
    return settings;
}
void TickGamepadInput(bool route_to_game) { if (const auto* api = Runtime()) api->tick(route_to_game); }
GamepadModernControlState GetGamepadModernControlState() noexcept {
    GamepadModernControlState result{};
    if (const auto* api = Runtime()) api->modern_state(&result);
    return result;
}
void NotifyMouseInputActivity() noexcept { if (const auto* api = Runtime()) api->mouse_activity(); }
void RefreshGamepadCursorForClient() noexcept { if (const auto* api = Runtime()) api->refresh_cursor(); }
bool ShouldSuppressNativeCursor() noexcept { if (const auto* api = Runtime()) return api->suppress_cursor(); return false; }
}
