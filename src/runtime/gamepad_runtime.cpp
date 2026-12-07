#include "gamepad_runtime.h"
#include "gamepad_host_bridge.h"
#include "feature_providers.h"
#include "runtime_state.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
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
constexpr std::size_t kRuntimeV1Size = offsetof(GamepadRuntimeExtension, motion);
constexpr std::size_t kMotionFieldEnd = kRuntimeV1Size + sizeof(const Pal4GamepadMotionPolicyV1*);
static_assert(kRuntimeV1Size == 60);

const GamepadRuntimeExtension* Runtime() {
    const auto* base = GamepadProvider();
    if (!base) return nullptr;
    if (base->struct_size < kRuntimeV1Size) {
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

const Pal4GamepadMotionPolicyV1* Motion() {
    const auto* api = Runtime();
    if (!api || api->routing.base.struct_size < kMotionFieldEnd) return nullptr;
    const auto* motion = api->motion;
    constexpr std::size_t motion_v1_size = offsetof(Pal4GamepadMotionPolicyV1, preserve_script_camera)
        + sizeof(decltype(Pal4GamepadMotionPolicyV1::preserve_script_camera));
    return motion && motion->struct_size >= motion_v1_size ? motion : nullptr;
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

Pal4GamepadMovementPlanV1 PlanGamepadMovement(
    float yaw, float target_x, float target_z, float magnitude, float delta_seconds) {
    if (const auto* motion = Motion(); motion && motion->movement) {
        Pal4GamepadMovementPlanV1 plan{};
        motion->movement(yaw, target_x, target_z, magnitude, delta_seconds, &plan);
        return plan;
    }
    // Pre-extension MODs rely on the host's original movement policy.
    const auto turn = BuildGamepadTurnTuning(yaw, target_x, target_z, delta_seconds, 360.0F, 20.0F);
    const auto settings = CurrentGamepadSettings();
    const auto pace = turn.use_walk_animation ? GamepadMovementTuning{0, 0.4F, 1.0F}
        : BuildGamepadMovementTuning(magnitude, settings.run_threshold, settings.fast_run_threshold);
    return {turn.direction_x, turn.direction_z, pace.mode, pace.speed_multiplier, pace.animation_multiplier};
}

bool PlanGamepadCamera(float stick_x, float stick_y, float delta_seconds, Pal4GamepadCameraDeltaV1& out) {
    if (const auto* motion = Motion(); motion && motion->camera) {
        return motion->camera(stick_x, stick_y, delta_seconds, &out) != 0;
    }
    if (!std::isfinite(delta_seconds) || delta_seconds <= 0.0F) return false;
    const auto settings = CurrentGamepadSettings();
    const float delta = (std::min)(delta_seconds, 0.1F);
    out = {stick_x * settings.sensitivity * delta * (settings.invert_x ? 1.0F : -1.0F),
           stick_y * settings.sensitivity * delta * (settings.invert_y ? 1.0F : -1.0F)};
    return true;
}

float PlanGamepadCameraDistance(float current, float mode_default) {
    if (const auto* motion = Motion(); motion && motion->distance) {
        return motion->distance(current, mode_default);
    }
    return SelectNextGamepadCameraDistance(current, mode_default);
}

bool ShouldSuppressGamepadRecenter(bool replacement_active, bool auto_recenter,
                                  bool gamepad_enabled, bool yaw_tracked) {
    // A policy cannot modify calls classified as observation-only or belonging
    // to a story camera. The hook owns the native call-site classification.
    if (!replacement_active || !auto_recenter || !gamepad_enabled || !yaw_tracked) return false;
    if (const auto* motion = Motion(); motion && motion->suppress_recenter) {
        return motion->suppress_recenter(replacement_active, auto_recenter, gamepad_enabled, yaw_tracked) != 0;
    }
    return ShouldSuppressGamepadCameraAutoRecenter(
        replacement_active, auto_recenter, gamepad_enabled, CurrentGamepadSettings().modern, yaw_tracked);
}

bool ShouldPreserveGamepadScriptCamera() {
    if (const auto* motion = Motion(); motion && motion->preserve_script_camera) {
        return motion->preserve_script_camera() != 0;
    }
    const auto settings = CurrentGamepadSettings();
    return settings.modern && settings.preserve_camera;
}
}
