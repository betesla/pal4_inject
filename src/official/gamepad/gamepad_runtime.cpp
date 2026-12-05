#include "gamepad_runtime.h"
#include "vr_runtime.h"
#include "vr_input.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <xinput.h>
#include "gamepad_host_bridge.h"
#include "../legacy_features.h"

#include "input_hooks.h"
#include "four_party_combat.h"
#include "gamepad_control_hooks.h"
#include "cegui_bindings.h"
#include "pal4inject/gamepad.h"
#include "pal4mods/gamepad_routing.h"
#include "pal4inject/ida_addresses.h"

#include "ui_snapshot_runtime.h"

namespace pal4::inject {
namespace {
const GamepadHostBridge* host = nullptr;
struct HostState {
    std::uintptr_t MainModuleBase() const { return host->main_base(); }
    void SetMainModuleBase(std::uintptr_t v) { host->set_main_base(v); }
    bool GamepadLogEnabled() const { return host->logging(); }
    void AppendEventLog(std::string_view v) { host->log(v.data(), v.size()); }
    void SetLastError(std::string_view v) { host->error(v.data(), v.size()); }
    bool GamepadModernControls() const {
        GamepadOwnedSettings settings{};
        return ReadOfficialGamepadSettings(&settings) ? settings.modern : host->modern();
    }
    bool GamepadEnabled() const { return host->enabled(); }
    Xbox360GamepadMapping GetGamepadMapping() const {
        GamepadOwnedSettings settings{};
        if (ReadOfficialGamepadSettings(&settings)) return DefaultXbox360GamepadMapping();
        std::uint8_t values[kXbox360ButtonCount]{};
        host->mapping(values);
        Xbox360GamepadMapping result{};
        for (std::size_t i = 0; i < kXbox360ButtonCount; ++i)
            result.bindings[i] = static_cast<GamepadAction>(values[i]);
        return result;
    }
    std::uint32_t LastPalivEntryObserved() const { return host->entry(); }
    void SetGamepadConnected(bool v) { host->connected(v); }
    void SetGamepadContext(GamepadInputContext v) { host->context(v); }
};
HostState& GamepadHostState() { static HostState s; return s; }
const Pal4GamepadV1* LocalGamepadProvider() { return &LegacyGamepadImplementation(); }
template<class F>
bool BridgeError(F&& call, std::string* error) {
    char message[512]{};
    const bool ok = call(message, sizeof(message));
    if (error) *error = message;
    return ok;
}
bool BridgeCegui(CeguiBindings* o, std::string* e) { return BridgeError([&](char* b, std::size_t n) { return host->cegui(o, b, n); }, e); }
bool BridgeKey(std::uint32_t k, bool up, bool bypass, std::string* e) { return BridgeError([&](char* b, std::size_t n) { return host->dispatch_key(k, up, bypass, b, n, nullptr); }, e); }
bool BridgeShell(bool* o, std::string* e) { return BridgeError([&](char* b, std::size_t n) { return host->shell_visible(o, b, n); }, e); }
bool BridgeNavigation(GamepadNavigationUiState* o, std::string* e) { return BridgeError([&](char* b, std::size_t n) { return host->navigation(o, b, n); }, e); }
bool BridgeCombatNavigation(CombatNavigationUiState* o, std::string* e) { return BridgeError([&](char* b, std::size_t n) { return host->combat_navigation(o, b, n); }, e); }
bool BridgeMenuNavigation(SystemMenuNavigationState* o, std::string* e) {
    GamepadMenuView view{};
    const bool ok = BridgeError([&](char* b, std::size_t n) { return host->menu_navigation(&view, b, n); }, e);
    if (ok && o) {
        std::copy(std::begin(view.main_pages), std::end(view.main_pages), o->main_pages.begin());
        std::copy(std::begin(view.sub_pages), std::end(view.sub_pages), o->sub_pages.begin());
        o->current_main_page = view.current_main_page;
        o->has_current_main_page = view.has_current_main_page;
    }
    return ok;
}
bool BridgeStandalone(StandaloneGamepadMenuState* o, std::string* e) { return BridgeError([&](char* b, std::size_t n) { return host->standalone_menu(o, b, n); }, e); }
bool BridgeCombatAction(CombatActionButton v, std::string* e) { return BridgeError([&](char* b, std::size_t n) { return host->combat_action(v, b, n); }, e); }
bool BridgeRoleSwitch(bool v, std::string* e) { return BridgeError([&](char* b, std::size_t n) { return host->role_switch(v, b, n); }, e); }
bool BridgeTradeSwitch(bool v, std::string* e) { return BridgeError([&](char* b, std::size_t n) { return host->trade_switch(v, b, n); }, e); }
#define GetRuntimeState GamepadHostState
#define GamepadProvider LocalGamepadProvider
#define TryGetCeguiBindings BridgeCegui
#define QuerySystemMenuShellVisible BridgeShell
#define QueryGamepadNavigationUiState BridgeNavigation
#define QueryCombatNavigationUiState BridgeCombatNavigation
#define QuerySystemMenuNavigationState BridgeMenuNavigation
#define QueryStandaloneGamepadMenuState BridgeStandalone
#define TryActivateCombatActionButton BridgeCombatAction
#define TryActivateSystemMenuRoleSwitch BridgeRoleSwitch
#define TryActivateTradeCategorySwitch BridgeTradeSwitch
#define VrEnabled host->vr_enabled
#define VrGamepadInputAllowed host->vr_input_allowed
#define DispatchVrKeyboardInput host->vr_key
#define ToggleVrUi host->vr_toggle
#define CycleGamepadCameraDistance host->cycle_camera
#define TryConsumeFourPartyGamepadY host->four_party_y


using GetInputManagerFn = void* (__cdecl*)();
using InputManagerGetKeyStateFn = SHORT (__thiscall*)(void*, int);
using UpdateKeyOrButtonStateFn = char (__thiscall*)(void*, int, int);

constexpr BYTE kTriggerThreshold = 128;
constexpr int kVerticalPageCount = 6;
constexpr int kMainPageCount = 7;
constexpr std::uint32_t kRepeatInitialDelayMs = 300;
constexpr std::uint32_t kRepeatIntervalMs = 110;
constexpr std::uint32_t kGamepadToMouseDebounceMs = 250;
constexpr std::uint32_t kCombatUiQueryIntervalMs = 100;
constexpr std::uint32_t kStandaloneMenuQueryIntervalMs = 100;
constexpr std::uint8_t kSystemMenuOpenValidationDelayFrames = 4;
constexpr std::uint8_t kSystemMenuHiddenConfirmationFrames = 2;
constexpr int kKeyCodeA = 97;
constexpr int kKeyCodeD = 100;
constexpr int kKeyCodeS = 115;
constexpr int kKeyCodeW = 119;
constexpr int kKeyCodeSpace = 32;

struct DirectionRepeatState {
    GamepadRepeatState up{};
    GamepadRepeatState down{};
    GamepadRepeatState left{};
    GamepadRepeatState right{};
};

struct GamepadRuntime {
    bool connected = false;
    bool system_menu_active = false;
    StandaloneGamepadMenuState standalone_menu{};
    DWORD last_menu_ui_query_tick = 0;
    DirectionRepeatState menu_stick_repeat{};
    std::uint8_t system_menu_validation_delay_frames = 0;
    std::uint8_t system_menu_hidden_frames = 0;
    GamepadInputContext context = GamepadInputContext::gameplay;
    std::uint32_t current_main_page = 0;
    std::uint32_t current_vertical_page = 0;
    XINPUT_STATE previous_state{};
    bool hold_w = false;
    bool hold_a = false;
    bool hold_s = false;
    bool hold_d = false;
    bool hold_space = false;
    bool raw_space_held = false;
    VrInputGate vr_input_gate;
    VrUiChord vr_ui_chord;
    GamepadDpadNavigationMode dpad_navigation_mode =
        GamepadDpadNavigationMode::gameplay_shortcuts;
    DirectionRepeatState dpad_repeat{};
    DirectionRepeatState combat_stick_repeat{};
    GamepadCombatWheelSector combat_wheel_sector =
        GamepadCombatWheelSector::none;
    bool combat_analog_navigation_active = false;
    bool combat_action_wheel_visible = false;
    DWORD last_combat_ui_query_tick = 0;
    std::array<GamepadRepeatState, kXbox360ButtonCount> button_repeat{};
    GamepadCombatSubstitutionState combat_substitution{};
    GamepadModernControlState modern_controls{};
    bool cursor_hide_requested = false;
    bool cursor_hidden_applied = false;
    bool cegui_cursor_hidden = false;
    bool win32_cursor_hidden = false;
    bool native_cursor_suppressed = false;
    HCURSOR saved_win32_cursor = nullptr;
    DWORD last_gamepad_activity_tick = 0;
};

GamepadRuntime& GetGamepadRuntime() {
    // The injected DLL may be detached under the loader lock, so retain the
    // input state for the process lifetime.
    static auto* runtime = new GamepadRuntime;
    return *runtime;
}

std::uintptr_t MainModuleBase() {
    auto& state = GetRuntimeState();
    std::uintptr_t base = state.MainModuleBase();
    if (base == 0) {
        base = reinterpret_cast<std::uintptr_t>(GetModuleHandleA(nullptr));
        state.SetMainModuleBase(base);
    }
    return base;
}

template <typename Fn>
Fn ResolveRuntimeFunction(const std::uint32_t ida_ea) {
    const auto base = MainModuleBase();
    return base == 0
        ? nullptr
        : reinterpret_cast<Fn>(ida::ResolveRuntimeAddress(base, ida_ea));
}

void LogGamepadEvent(const std::string_view text) {
    auto& state = GetRuntimeState();
    if (state.GamepadLogEnabled()) {
        state.AppendEventLog(std::string("gamepad:") + std::string(text));
    }
}

bool IsMouseOverActiveGameWindow() {
    const HWND window = GetActiveWindow();
    POINT mouse{};
    RECT client{};
    return window && window == GetForegroundWindow() &&
        GetCursorPos(&mouse) && ScreenToClient(window, &mouse) &&
        GetClientRect(window, &client) && PtInRect(&client, mouse);
}

bool ApplyGamepadCursorVisibility(GamepadRuntime* const runtime) {
    if (!runtime) {
        return false;
    }

    CeguiBindings bindings{};
    std::string error;
    const bool bindings_ready =
        TryGetCeguiBindings(&bindings, &error) &&
        bindings.get_mouse_cursor_singleton_ptr;
    void* const cursor = bindings_ready
        ? bindings.get_mouse_cursor_singleton_ptr()
        : nullptr;
    bool cegui_cursor_visible = cursor && bindings.mouse_cursor_is_visible
        ? bindings.mouse_cursor_is_visible(cursor)
        : false;
    if (cursor && runtime->cursor_hide_requested) {
        if (cegui_cursor_visible && bindings.mouse_cursor_hide) {
            bindings.mouse_cursor_hide(cursor);
            runtime->cegui_cursor_hidden = true;
            cegui_cursor_visible = false;
        }
    } else if (cursor && runtime->cegui_cursor_hidden) {
        if (bindings.mouse_cursor_show) {
            bindings.mouse_cursor_show(cursor);
            runtime->cegui_cursor_hidden = false;
            cegui_cursor_visible = true;
        }
    }

    // CEGUI can report visible before it has an image to draw. In that case
    // the game still needs the Win32 cursor.
    const bool cegui_cursor_has_image = cursor && bindings.mouse_cursor_get_image &&
        bindings.mouse_cursor_get_image(cursor);
    const auto presentation = SelectGamepadCursorPresentation(
        runtime->cursor_hide_requested, cegui_cursor_visible, cegui_cursor_has_image);
    const bool suppress_native =
        presentation != GamepadCursorPresentation::native_only;
    runtime->native_cursor_suppressed = suppress_native;
    const bool owns_native_cursor = IsMouseOverActiveGameWindow();
    if (owns_native_cursor) {
        if (suppress_native) {
            if (const HCURSOR cursor_to_restore = GetCursor()) {
                runtime->saved_win32_cursor = cursor_to_restore;
            }
            runtime->win32_cursor_hidden = true;
            SetCursor(nullptr);
        } else if (runtime->win32_cursor_hidden) {
            const HCURSOR cursor_to_restore = runtime->saved_win32_cursor;
            SetCursor(cursor_to_restore ? cursor_to_restore : LoadCursor(nullptr, IDC_ARROW));
            runtime->saved_win32_cursor = nullptr;
            runtime->win32_cursor_hidden = false;
        } else if (!runtime->connected && !GetCursor() && !GetCapture() &&
                   !(GetKeyState(VK_RBUTTON) & 0x8000)) {
            SetCursor(LoadCursor(nullptr, IDC_ARROW));
        }
    }

    const bool visibility_applied =
        (!owns_native_cursor || runtime->win32_cursor_hidden == suppress_native) &&
        (runtime->cursor_hide_requested ? !cegui_cursor_visible : !runtime->cegui_cursor_hidden);
    if (visibility_applied &&
        runtime->cursor_hidden_applied != runtime->cursor_hide_requested) {
        runtime->cursor_hidden_applied = runtime->cursor_hide_requested;
        LogGamepadEvent(runtime->cursor_hidden_applied
            ? "cursor_hidden=1 input=gamepad"
            : "cursor_hidden=0 input=mouse");
    }
    return visibility_applied;
}

void RequestGamepadCursorHidden(
    GamepadRuntime* const runtime,
    const bool hidden) {
    if (!runtime) {
        return;
    }
    runtime->cursor_hide_requested = hidden;
    ApplyGamepadCursorVisibility(runtime);
}

bool ReadGamepadState(XINPUT_STATE* const state) {
    if (!state) return false;
    *state = {};
    const auto* gamepad = GamepadProvider();
    Pal4GamepadSampleV1 sample{};
    if (!gamepad || !gamepad->read(&sample)) return false;
    state->dwPacketNumber = sample.packet;
    state->Gamepad.wButtons = sample.buttons;
    state->Gamepad.bLeftTrigger = sample.left_trigger;
    state->Gamepad.bRightTrigger = sample.right_trigger;
    state->Gamepad.sThumbLX = sample.left_x;
    state->Gamepad.sThumbLY = sample.left_y;
    state->Gamepad.sThumbRX = sample.right_x;
    state->Gamepad.sThumbRY = sample.right_y;
    return true;
}

bool SendUiSeamKey(const std::uint32_t virtual_key, const bool key_up) {
    std::string error;
    const bool ok = BridgeKey(
        virtual_key, key_up, true, &error);
    if (!ok && !error.empty()) {
        GetRuntimeState().SetLastError(error);
    }
    return ok;
}

bool SendInjectedKeyboardInput(
    const std::uint32_t virtual_key,
    const bool key_up) {
    if (VrEnabled()) return DispatchVrKeyboardInput(virtual_key, key_up);
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = static_cast<WORD>(virtual_key);
    input.ki.dwFlags = key_up ? KEYEVENTF_KEYUP : 0;
    return SendInput(1, &input, sizeof(input)) == 1;
}

bool UpdateGameplayKeyRawState(const int key_code, const bool pressed) {
    const auto get_input_manager =
        ResolveRuntimeFunction<GetInputManagerFn>(ida::kGetInputManager);
    const auto update_key_or_button_state =
        ResolveRuntimeFunction<UpdateKeyOrButtonStateFn>(ida::kUpdateKeyOrButtonState);
    if (!get_input_manager || !update_key_or_button_state) {
        GetRuntimeState().SetLastError("gamepad gameplay input helpers are unavailable");
        return false;
    }
    void* const input_manager = get_input_manager();
    if (!input_manager) {
        GetRuntimeState().SetLastError("gamepad GetInputManager returned null");
        return false;
    }
    update_key_or_button_state(input_manager, key_code, pressed ? 1 : 0);
    return true;
}

bool TapInjectedKey(const std::uint32_t virtual_key) {
    return SendInjectedKeyboardInput(virtual_key, false) &&
        SendInjectedKeyboardInput(virtual_key, true);
}

void SetInjectedKeyboardKeyHeld(
    const bool pressed,
    const std::uint32_t virtual_key,
    bool* const held_flag) {
    if (!held_flag || *held_flag == pressed) {
        return;
    }
    if (!SendInjectedKeyboardInput(virtual_key, !pressed)) {
        GetRuntimeState().SetLastError(
            "gamepad failed to mirror a keyboard key state");
        return;
    }
    *held_flag = pressed;
    LogGamepadEvent(
        std::string("keyboard_mirror virtual_key=") +
        std::to_string(virtual_key) +
        " pressed=" + (pressed ? "1" : "0"));
}

bool UpdateGameplayKeyMirror(
    const bool pressed,
    const int key_code,
    bool* const was_pressed) {
    if (!was_pressed) {
        return false;
    }
    if (!pressed && !*was_pressed) {
        return true;
    }
    const auto get_input_manager =
        ResolveRuntimeFunction<GetInputManagerFn>(ida::kGetInputManager);
    const auto get_key_state =
        ResolveRuntimeFunction<InputManagerGetKeyStateFn>(ida::kInputManagerGetKeyState);
    const auto update_key_state =
        ResolveRuntimeFunction<UpdateKeyOrButtonStateFn>(ida::kUpdateKeyOrButtonState);
    if (!get_input_manager || !get_key_state || !update_key_state) {
        GetRuntimeState().SetLastError(
            "gamepad gameplay key-mirror helpers are unavailable");
        return false;
    }
    void* const input_manager = get_input_manager();
    if (!input_manager) {
        GetRuntimeState().SetLastError(
            "gamepad GetInputManager returned null for key mirror");
        return false;
    }

    const auto raw_state = static_cast<std::uint8_t>(
        get_key_state(input_manager, key_code));
    const auto plan = BuildGamepadKeyMirrorPlan(
        pressed,
        *was_pressed,
        raw_state);
    for (std::uint8_t index = 0; index < plan.press_updates; ++index) {
        update_key_state(input_manager, key_code, 1);
    }
    for (std::uint8_t index = 0; index < plan.release_updates; ++index) {
        update_key_state(input_manager, key_code, 0);
    }
    if (*was_pressed != pressed) {
        LogGamepadEvent(
            std::string("gameplay_key_mirror key_code=") +
            std::to_string(key_code) +
            " pressed=" +
            (pressed ? "1" : "0") +
            " raw_before=" + std::to_string(raw_state) +
            " press_updates=" + std::to_string(plan.press_updates) +
            " release_updates=" + std::to_string(plan.release_updates));
    }
    *was_pressed = pressed;
    return true;
}

bool TapUiSeamKey(const std::uint32_t virtual_key) {
    return SendUiSeamKey(virtual_key, false) &&
        SendUiSeamKey(virtual_key, true);
}

void SetHeldKey(
    const bool pressed,
    const int key_code,
    bool* const held_flag) {
    if (!held_flag) {
        return;
    }
    if (!pressed) {
        *held_flag = false;
        return;
    }
    // PAL4 clears non-physical keys at the beginning of every input frame.
    // Applying the state twice advances it from "just pressed" to "held".
    if (UpdateGameplayKeyRawState(key_code, true) &&
        UpdateGameplayKeyRawState(key_code, true)) {
        *held_flag = true;
    }
}

void ReleaseGameplayHolds(GamepadRuntime* const runtime) {
    if (!runtime) {
        return;
    }
    runtime->hold_w = false;
    runtime->hold_a = false;
    runtime->hold_s = false;
    runtime->hold_d = false;
    runtime->modern_controls = {};
}

void ReleaseDirectKeyboardHolds(GamepadRuntime* const runtime) {
    if (!runtime) {
        return;
    }
    SetInjectedKeyboardKeyHeld(false, VK_SPACE, &runtime->hold_space);
    if (runtime->raw_space_held) {
        UpdateGameplayKeyMirror(
            false,
            kKeyCodeSpace,
            &runtime->raw_space_held);
    }
}

const Pal4GamepadRoutingV1* GamepadRouting() noexcept {
    const auto* base = GamepadProvider();
    if (!base || base->struct_size < sizeof(Pal4GamepadRoutingV1)) return nullptr;
    return reinterpret_cast<const Pal4GamepadRoutingV1*>(base);
}

GamepadInputContext DetermineContext(const GamepadRuntime& runtime) {
    if (const auto* routing = GamepadRouting(); routing && routing->context) {
        return static_cast<GamepadInputContext>(routing->context(
            GetRuntimeState().LastPalivEntryObserved() != 0,
            runtime.system_menu_active, runtime.standalone_menu.visible));
    }
    return ResolveGamepadInputContext(
        GetRuntimeState().LastPalivEntryObserved() != 0,
        runtime.system_menu_active,
        runtime.standalone_menu.visible);
}

bool IsButtonPressed(
    const XINPUT_STATE& state,
    const Xbox360Button button) {
    WORD mask = 0;
    switch (button) {
    case Xbox360Button::a:
        mask = XINPUT_GAMEPAD_A;
        break;
    case Xbox360Button::b:
        mask = XINPUT_GAMEPAD_B;
        break;
    case Xbox360Button::x:
        mask = XINPUT_GAMEPAD_X;
        break;
    case Xbox360Button::y:
        mask = XINPUT_GAMEPAD_Y;
        break;
    case Xbox360Button::left_shoulder:
        mask = XINPUT_GAMEPAD_LEFT_SHOULDER;
        break;
    case Xbox360Button::right_shoulder:
        mask = XINPUT_GAMEPAD_RIGHT_SHOULDER;
        break;
    case Xbox360Button::back:
        mask = XINPUT_GAMEPAD_BACK;
        break;
    case Xbox360Button::start:
        mask = XINPUT_GAMEPAD_START;
        break;
    case Xbox360Button::left_thumb:
        mask = XINPUT_GAMEPAD_LEFT_THUMB;
        break;
    case Xbox360Button::right_thumb:
        mask = XINPUT_GAMEPAD_RIGHT_THUMB;
        break;
    case Xbox360Button::left_trigger:
        return state.Gamepad.bLeftTrigger >= kTriggerThreshold;
    case Xbox360Button::right_trigger:
        return state.Gamepad.bRightTrigger >= kTriggerThreshold;
    case Xbox360Button::count:
        return false;
    }
    return (state.Gamepad.wButtons & mask) != 0;
}

bool IsButtonJustPressed(
    const XINPUT_STATE& current,
    const XINPUT_STATE& previous,
    const Xbox360Button button) {
    return IsButtonPressed(current, button) && !IsButtonPressed(previous, button);
}

bool OpenSystemMenuPage(
    GamepadRuntime* const runtime,
    const std::uint32_t virtual_key) {
    if (!runtime) {
        return false;
    }
    const bool dispatched = TapInjectedKey(virtual_key);
    if (dispatched) {
        runtime->system_menu_active = true;
        if (virtual_key >= VK_F1 && virtual_key <= VK_F7) {
            runtime->current_main_page = virtual_key - VK_F1;
        }
        runtime->current_vertical_page = 0;
        runtime->system_menu_validation_delay_frames =
            kSystemMenuOpenValidationDelayFrames;
        runtime->system_menu_hidden_frames = 0;
    }
    ReleaseGameplayHolds(runtime);
    LogGamepadEvent(
        std::string("system_menu_page_key virtual_key=") +
        std::to_string(virtual_key) +
        " dispatched=" + (dispatched ? "1" : "0"));
    return dispatched;
}

void ResetSystemMenuState(GamepadRuntime* const runtime) {
    if (!runtime) {
        return;
    }
    runtime->system_menu_active = false;
    runtime->system_menu_validation_delay_frames = 0;
    runtime->system_menu_hidden_frames = 0;
    runtime->current_main_page = 0;
    runtime->current_vertical_page = 0;
}

void SynchronizeSystemMenuShellVisibility(
    GamepadRuntime* const runtime) {
    if (!runtime || !runtime->system_menu_active) {
        return;
    }
    if (runtime->system_menu_validation_delay_frames != 0) {
        --runtime->system_menu_validation_delay_frames;
        return;
    }

    bool shell_visible = true;
    std::string error;
    if (!QuerySystemMenuShellVisible(&shell_visible, &error)) {
        if (!error.empty()) {
            GetRuntimeState().SetLastError(error);
        }
        return;
    }
    if (shell_visible) {
        runtime->system_menu_hidden_frames = 0;
        return;
    }
    if (++runtime->system_menu_hidden_frames >=
        kSystemMenuHiddenConfirmationFrames) {
        ResetSystemMenuState(runtime);
        ReleaseGameplayHolds(runtime);
        LogGamepadEvent(
            "system_menu_invalidated reason=shell_missing_confirmed");
    }
}

void ExecuteImmediateAction(
    GamepadRuntime* const runtime,
    const GamepadAction action) {
    if (!runtime) {
        return;
    }
    switch (action) {
    case GamepadAction::confirm:
        // Confirm is a direct held Space-key mapping handled in
        // UpdateMappedButtons, so every original input path sees the same key.
        break;
    case GamepadAction::cancel:
        {
            GamepadNavigationUiState navigation_state{};
            std::string error;
            bool menu_navigation_visible = false;
            bool combat_navigation_visible = false;
            if (QueryGamepadNavigationUiState(&navigation_state, &error)) {
                runtime->system_menu_active = navigation_state.menu.visible;
                menu_navigation_visible =
                    navigation_state.menu.menu_navigation_visible;
                combat_navigation_visible =
                    navigation_state.combat_navigation_visible;
            } else if (!error.empty()) {
                GetRuntimeState().SetLastError(error);
            }
            const auto context = DetermineContext(*runtime);
            if (ShouldDispatchGamepadCancel(context) ||
                menu_navigation_visible ||
                combat_navigation_visible) {
                const bool dispatched = TapUiSeamKey(VK_ESCAPE);
                LogGamepadEvent(
                    std::string("cancel context=") + ToString(context) +
                    " combat=" +
                    (combat_navigation_visible ? "1" : "0") +
                    " dispatched=" + (dispatched ? "1" : "0"));
            }
        }
        ReleaseGameplayHolds(runtime);
        break;
    case GamepadAction::run_toggle:
        TapInjectedKey('R');
        break;
    case GamepadAction::auto_forward:
        TapInjectedKey('F');
        break;
    case GamepadAction::map:
        TapInjectedKey('M');
        break;
    case GamepadAction::switch_leader:
        if (DetermineContext(*runtime) == GamepadInputContext::gameplay) {
            TapInjectedKey(VK_TAB);
        }
        break;
    case GamepadAction::camera_distance_cycle:
        if (DetermineContext(*runtime) == GamepadInputContext::gameplay &&
            !CycleGamepadCameraDistance()) {
            GetRuntimeState().SetLastError(
                "gamepad camera-distance control is unavailable");
        }
        break;
    case GamepadAction::system_menu:
        OpenSystemMenuPage(runtime, VK_F7);
        break;
    case GamepadAction::place_marker:
        if (DetermineContext(*runtime) == GamepadInputContext::gameplay) {
            // The outer window treats V key-up as a dialogue-volume hotkey.
            if (VrEnabled()) TapUiSeamKey('V');
            else TapInjectedKey('V');
        }
        break;
    case GamepadAction::maze_skill:
        if (DetermineContext(*runtime) == GamepadInputContext::gameplay) {
            TapInjectedKey('C');
        }
        break;
    case GamepadAction::role_page:
        OpenSystemMenuPage(runtime, VK_F1);
        break;
    case GamepadAction::item_page:
        OpenSystemMenuPage(runtime, VK_F2);
        break;
    case GamepadAction::equipment_page:
        OpenSystemMenuPage(runtime, VK_F3);
        break;
    case GamepadAction::magic_page:
        OpenSystemMenuPage(runtime, VK_F4);
        break;
    case GamepadAction::system_page:
        OpenSystemMenuPage(runtime, VK_F7);
        break;
    case GamepadAction::combat_attack:
    case GamepadAction::combat_defend:
        {
            std::string error;
            const bool attack = action == GamepadAction::combat_attack;
            const bool dispatched = TryActivateCombatActionButton(
                attack
                    ? CombatActionButton::attack
                    : CombatActionButton::defend,
                &error);
            if (!error.empty()) {
                GetRuntimeState().SetLastError(error);
            }
            LogGamepadEvent(
                std::string("combat_shortcut action=") +
                (attack ? "attack" : "defend") +
                " dispatched=" + (dispatched ? "1" : "0"));
        }
        break;
    case GamepadAction::none:
    case GamepadAction::mouse_left:
    case GamepadAction::main_page_previous:
    case GamepadAction::main_page_next:
    case GamepadAction::sub_page_previous:
    case GamepadAction::sub_page_next:
        break;
    }
}

bool IsRepeatingPageAction(const GamepadAction action) {
    return action == GamepadAction::main_page_previous ||
        action == GamepadAction::main_page_next ||
        action == GamepadAction::sub_page_previous ||
        action == GamepadAction::sub_page_next;
}

void ExecutePageAction(
    GamepadRuntime* const runtime,
    const GamepadAction action) {
    if (!runtime || !runtime->system_menu_active) {
        return;
    }

    SystemMenuNavigationState navigation{};
    std::string error;
    if (!QuerySystemMenuNavigationState(&navigation, &error)) {
        if (!error.empty()) {
            GetRuntimeState().SetLastError(error);
        }
        LogGamepadEvent(
            std::string("page_action action=") + ToString(action) +
            " skipped=navigation_snapshot_unavailable");
        return;
    }
    if (navigation.has_current_main_page &&
        runtime->current_main_page != navigation.current_main_page) {
        runtime->current_main_page = navigation.current_main_page;
        runtime->current_vertical_page = 0;
    }

    if (action == GamepadAction::main_page_previous ||
        action == GamepadAction::main_page_next) {
        const int delta = action == GamepadAction::main_page_previous ? -1 : 1;
        const int next_page = FindNextAvailableGamepadPage(
            static_cast<int>(runtime->current_main_page),
            delta,
            navigation.main_pages.data(),
            kMainPageCount);
        if (next_page < 0 ||
            next_page == static_cast<int>(runtime->current_main_page)) {
            LogGamepadEvent(
                std::string("page_action action=") + ToString(action) +
                " skipped=no_other_available_main_page");
            return;
        }
        const bool dispatched = TapUiSeamKey(VK_F1 + next_page);
        if (dispatched) {
            runtime->current_main_page =
                static_cast<std::uint32_t>(next_page);
            runtime->current_vertical_page = 0;
        }
        LogGamepadEvent(
            std::string("page_action action=") + ToString(action) +
            " main_page=" + std::to_string(next_page) +
            " dispatched=" + (dispatched ? "1" : "0"));
        return;
    }

    if (!navigation.has_current_main_page) {
        LogGamepadEvent(
            std::string("page_action action=") + ToString(action) +
            " skipped=no_active_main_page");
        return;
    }
    const int delta = action == GamepadAction::sub_page_previous ? -1 : 1;
    const int next_page = FindNextAvailableGamepadPage(
        static_cast<int>(runtime->current_vertical_page),
        delta,
        navigation.sub_pages.data(),
        kVerticalPageCount);
    if (next_page < 0 ||
        next_page == static_cast<int>(runtime->current_vertical_page)) {
        LogGamepadEvent(
            std::string("page_action action=") + ToString(action) +
            " skipped=no_other_available_sub_page");
        return;
    }
    const bool dispatched = TapUiSeamKey('1' + next_page);
    if (dispatched) {
        runtime->current_vertical_page =
            static_cast<std::uint32_t>(next_page);
    }
    LogGamepadEvent(
        std::string("page_action action=") + ToString(action) +
        " sub_page=" + std::to_string(next_page) +
        " dispatched=" + (dispatched ? "1" : "0"));
}

void RefreshStandaloneMenuState(GamepadRuntime* const runtime, const DWORD now_ms) {
    StandaloneGamepadMenuState menu{};
    std::string error;
    if (QueryStandaloneGamepadMenuState(&menu, &error)) {
        if (menu.visible != runtime->standalone_menu.visible ||
            menu.trade_visible != runtime->standalone_menu.trade_visible) {
            runtime->menu_stick_repeat = {};
            runtime->dpad_repeat = {};
            ReleaseGameplayHolds(runtime);
            LogGamepadEvent(std::string("standalone_menu visible=") +
                (menu.visible ? "1" : "0") +
                " trade=" + (menu.trade_visible ? "1" : "0"));
        }
        runtime->standalone_menu = menu;
    } else if (!error.empty()) {
        GetRuntimeState().SetLastError(error);
    }
    runtime->last_menu_ui_query_tick = now_ms;
}

void UpdateMappedButtons(
    GamepadRuntime* const runtime,
    const XINPUT_STATE& current,
    const XINPUT_STATE& previous,
    const Xbox360GamepadMapping& mapping,
    const DWORD now_ms) {
    if (!runtime) {
        return;
    }
    std::array<bool, kXbox360ButtonCount> pressed_buttons{};
    std::array<bool, kXbox360ButtonCount> previous_buttons{};
    for (std::size_t index = 0; index < kXbox360ButtonCount; ++index) {
        pressed_buttons[index] = IsButtonPressed(
            current,
            static_cast<Xbox360Button>(index));
        previous_buttons[index] = IsButtonPressed(
            previous,
            static_cast<Xbox360Button>(index));
    }
    const auto y_index = static_cast<std::size_t>(Xbox360Button::y);
    if (TryConsumeFourPartyGamepadY(pressed_buttons[y_index],
                                    pressed_buttons[y_index] && !previous_buttons[y_index])) {
        pressed_buttons[y_index] = false;
    }
    GamepadInputContext input_context = DetermineContext(*runtime);
    constexpr std::array context_sensitive_buttons{
        Xbox360Button::a,
        Xbox360Button::b,
        Xbox360Button::x,
        Xbox360Button::y,
        Xbox360Button::back,
        Xbox360Button::start,
        Xbox360Button::left_shoulder,
        Xbox360Button::right_shoulder,
        Xbox360Button::left_trigger,
        Xbox360Button::right_trigger,
    };
    bool context_sensitive_button_just_pressed = false;
    for (const auto button : context_sensitive_buttons) {
        if (IsButtonJustPressed(current, previous, button)) {
            context_sensitive_button_just_pressed = true;
            break;
        }
    }
    bool combat_navigation_visible = false;
    bool combat_action_wheel_visible = false;
    if (context_sensitive_button_just_pressed) {
        GamepadNavigationUiState navigation_state{};
        std::string error;
        if (QueryGamepadNavigationUiState(&navigation_state, &error)) {
            combat_navigation_visible =
                navigation_state.combat_navigation_visible;
            combat_action_wheel_visible =
                navigation_state.combat_action_wheel_visible;
            if (runtime->standalone_menu.visible) {
                input_context = GamepadInputContext::menu;
            } else if (navigation_state.menu.visible) {
                runtime->system_menu_active = true;
                input_context = GamepadInputContext::system_menu;
            } else if (navigation_state.menu.menu_navigation_visible) {
                input_context = GamepadInputContext::menu;
            }
        } else if (!error.empty()) {
            GetRuntimeState().SetLastError(error);
        }
    }
    const auto substitution = BuildGamepadCombatSubstitutionPlan(
        combat_navigation_visible && input_context == GamepadInputContext::gameplay,
        pressed_buttons,
        previous_buttons,
        runtime->combat_substitution);
    pressed_buttons = substitution.buttons;
    if (substitution.slot >= 0) {
        constexpr std::array targets{
            CombatActionButton::substitution_left,
            CombatActionButton::substitution_middle,
            CombatActionButton::substitution_right,
        };
        ReleaseDirectKeyboardHolds(runtime);
        std::string error;
        const bool dispatched = TryActivateCombatActionButton(
            targets[static_cast<std::size_t>(substitution.slot)], &error);
        if (!error.empty()) {
            GetRuntimeState().SetLastError(error);
        }
        LogGamepadEvent(std::string("combat_substitution slot=") +
            std::to_string(substitution.slot + 1) +
            " dispatched=" + (dispatched ? "1" : "0"));
    }
    const bool space_held = IsMappedGamepadActionPressed(
        mapping, GamepadAction::confirm, pressed_buttons);
    for (std::size_t index = 0; index < kXbox360ButtonCount; ++index) {
        const auto button = static_cast<Xbox360Button>(index);
        const auto* routing = GamepadRouting();
        const auto configured = GetGamepadBinding(mapping, button);
        const auto action = routing && routing->action
            ? static_cast<GamepadAction>(routing->action(static_cast<int>(button), static_cast<int>(configured),
                static_cast<int>(input_context), combat_navigation_visible, combat_action_wheel_visible))
            : ResolveGamepadActionForContext(button, configured, input_context,
                combat_navigation_visible, combat_action_wheel_visible);
        const bool pressed = pressed_buttons[index];
        if (action == GamepadAction::confirm) {
            runtime->button_repeat[index] = {};
            continue;
        }
        if (action == GamepadAction::mouse_left) {
            runtime->button_repeat[index] = {};
            continue;
        }
        if (IsRepeatingPageAction(action)) {
            const bool trade_category = runtime->standalone_menu.trade_visible &&
                (button == Xbox360Button::left_shoulder ||
                 button == Xbox360Button::right_shoulder);
            const bool repeat = ConsumeGamepadRepeat(
                pressed && (trade_category || input_context == GamepadInputContext::system_menu),
                now_ms,
                kRepeatInitialDelayMs,
                kRepeatIntervalMs,
                &runtime->button_repeat[index]);
            if (repeat && trade_category) {
                const bool next = button == Xbox360Button::right_shoulder;
                std::string error;
                const bool dispatched = TryActivateTradeCategorySwitch(next, &error);
                if (!error.empty()) {
                    GetRuntimeState().SetLastError(error);
                }
                LogGamepadEvent(std::string("trade_category direction=") +
                    (next ? "next" : "previous") +
                    " dispatched=" + (dispatched ? "1" : "0"));
            } else if (repeat) {
                ExecutePageAction(runtime, action);
            }
            continue;
        }
        runtime->button_repeat[index] = {};
        if (pressed && !previous_buttons[index]) {
            ExecuteImmediateAction(runtime, action);
        }
    }
    SetInjectedKeyboardKeyHeld(space_held, VK_SPACE, &runtime->hold_space);
    UpdateGameplayKeyMirror(
        space_held,
        kKeyCodeSpace,
        &runtime->raw_space_held);
}

void DispatchRepeatedDpad(
    const bool pressed,
    GamepadRepeatState* const repeat,
    const std::uint32_t virtual_key,
    const DWORD now_ms) {
    if (ConsumeGamepadRepeat(
            pressed,
            now_ms,
            kRepeatInitialDelayMs,
            kRepeatIntervalMs,
            repeat)) {
        TapUiSeamKey(virtual_key);
    }
}

void DispatchRepeatedRoleSwitchOrDpad(
    const bool pressed,
    GamepadRepeatState* const repeat,
    const bool next,
    const std::uint32_t fallback_virtual_key,
    const DWORD now_ms) {
    if (!ConsumeGamepadRepeat(
            pressed,
            now_ms,
            kRepeatInitialDelayMs,
            kRepeatIntervalMs,
            repeat)) {
        return;
    }

    std::string error;
    if (TryActivateSystemMenuRoleSwitch(next, &error)) {
        LogGamepadEvent(std::string("role_switch direction=") +
            (next ? "next" : "previous") + " dispatched=1");
        return;
    }
    if (!error.empty()) {
        GetRuntimeState().SetLastError(error);
    }
    TapUiSeamKey(fallback_virtual_key);
}

std::uint32_t VirtualKeyForDpadDirection(
    const GamepadDpadDirection direction) noexcept {
    switch (direction) {
    case GamepadDpadDirection::up:
        return VK_UP;
    case GamepadDpadDirection::down:
        return VK_DOWN;
    case GamepadDpadDirection::left:
        return VK_LEFT;
    case GamepadDpadDirection::right:
        return VK_RIGHT;
    }
    return 0;
}

void DispatchCombatWheelSelection(
    GamepadRuntime* const runtime,
    const GamepadAnalogStick& stick) {
    if (!runtime) {
        return;
    }
    const auto sector = SelectGamepadCombatWheelSector(
        stick,
        runtime->combat_wheel_sector);
    if (sector == runtime->combat_wheel_sector) {
        return;
    }
    runtime->combat_wheel_sector = sector;
    const auto plan = BuildGamepadCombatWheelNavigationPlan(sector);
    for (std::size_t index = 0; index < plan.count; ++index) {
        const auto virtual_key = VirtualKeyForDpadDirection(
            plan.directions[index]);
        if (virtual_key != 0) {
            TapUiSeamKey(virtual_key);
        }
    }
    LogGamepadEvent(
        std::string("combat_wheel sector=") +
        std::to_string(static_cast<unsigned int>(sector)) +
        " steps=" + std::to_string(plan.count));
}

void DispatchUiStickNavigation(
    DirectionRepeatState* const repeat,
    const GamepadAnalogStick& stick,
    const DWORD now_ms) {
    const auto axes = BuildGamepadUiNavigationAxes(stick);
    DispatchRepeatedDpad(axes.up, &repeat->up, VK_UP, now_ms);
    DispatchRepeatedDpad(axes.down, &repeat->down, VK_DOWN, now_ms);
    DispatchRepeatedDpad(axes.left, &repeat->left, VK_LEFT, now_ms);
    DispatchRepeatedDpad(axes.right, &repeat->right, VK_RIGHT, now_ms);
}

void RefreshCombatAnalogUiState(
    GamepadRuntime* const runtime,
    const DWORD now_ms) {
    if (!runtime) {
        return;
    }
    CombatNavigationUiState ui_state{};
    std::string error;
    if (QueryCombatNavigationUiState(&ui_state, &error)) {
        const bool wheel_changed =
            runtime->combat_action_wheel_visible !=
            ui_state.action_wheel_visible;
        runtime->combat_analog_navigation_active = ui_state.visible;
        runtime->combat_action_wheel_visible =
            ui_state.action_wheel_visible;
        if (wheel_changed || !ui_state.visible) {
            runtime->combat_wheel_sector =
                GamepadCombatWheelSector::none;
            runtime->combat_stick_repeat = {};
        }
    } else if (!error.empty()) {
        GetRuntimeState().SetLastError(error);
    }
    runtime->last_combat_ui_query_tick = now_ms;
}

void UpdateDpadNavigation(
    GamepadRuntime* const runtime,
    const XINPUT_STATE& current,
    const XINPUT_STATE& previous,
    const GamepadInputContext context,
    const DWORD now_ms) {
    if (!runtime) {
        return;
    }
    constexpr WORD kDpadMask =
        XINPUT_GAMEPAD_DPAD_UP |
        XINPUT_GAMEPAD_DPAD_DOWN |
        XINPUT_GAMEPAD_DPAD_LEFT |
        XINPUT_GAMEPAD_DPAD_RIGHT;
    const bool any_pressed =
        (current.Gamepad.wButtons & kDpadMask) != 0;
    const bool any_was_pressed =
        (previous.Gamepad.wButtons & kDpadMask) != 0;
    if (!any_pressed) {
        runtime->dpad_navigation_mode =
            GamepadDpadNavigationMode::gameplay_shortcuts;
    } else if (!any_was_pressed || context != runtime->context) {
        bool system_menu_visible = false;
        bool menu_navigation_visible = false;
        bool combat_navigation_visible = false;
        if (context == GamepadInputContext::gameplay) {
            GamepadNavigationUiState ui_state{};
            std::string error;
            if (QueryGamepadNavigationUiState(&ui_state, &error)) {
                system_menu_visible = ui_state.menu.visible;
                menu_navigation_visible =
                    ui_state.menu.menu_navigation_visible;
                combat_navigation_visible =
                    ui_state.combat_navigation_visible;
                if (system_menu_visible) {
                    runtime->system_menu_active = true;
                }
            } else if (!error.empty()) {
                GetRuntimeState().SetLastError(error);
            }
        }
        const auto* routing = GamepadRouting();
        runtime->dpad_navigation_mode = routing && routing->dpad_mode
            ? static_cast<GamepadDpadNavigationMode>(routing->dpad_mode(static_cast<int>(context),
                system_menu_visible, menu_navigation_visible, combat_navigation_visible))
            : SelectGamepadDpadNavigationMode(
                context,
                system_menu_visible,
                menu_navigation_visible,
                combat_navigation_visible);
        const char* mode_name = "gameplay";
        if (runtime->dpad_navigation_mode ==
            GamepadDpadNavigationMode::plain_ui) {
            mode_name = "ui";
        } else if (runtime->dpad_navigation_mode ==
                   GamepadDpadNavigationMode::system_menu) {
            mode_name = "system_menu";
        }
        LogGamepadEvent(
            std::string("dpad_navigation mode=") +
            mode_name +
            " context=" + ToString(context) +
            " visible_menu=" +
            ((system_menu_visible || menu_navigation_visible) ? "1" : "0") +
            " visible_combat=" +
            (combat_navigation_visible ? "1" : "0"));
    }
    if (runtime->dpad_navigation_mode ==
        GamepadDpadNavigationMode::gameplay_shortcuts) {
        constexpr std::array shortcuts{
            std::pair{XINPUT_GAMEPAD_DPAD_UP, GamepadDpadDirection::up},
            std::pair{XINPUT_GAMEPAD_DPAD_DOWN, GamepadDpadDirection::down},
            std::pair{XINPUT_GAMEPAD_DPAD_LEFT, GamepadDpadDirection::left},
            std::pair{XINPUT_GAMEPAD_DPAD_RIGHT, GamepadDpadDirection::right},
        };
        std::array<GamepadRepeatState*, 4> repeat_states{
            &runtime->dpad_repeat.up,
            &runtime->dpad_repeat.down,
            &runtime->dpad_repeat.left,
            &runtime->dpad_repeat.right,
        };
        for (std::size_t index = 0; index < shortcuts.size(); ++index) {
            const auto [mask, direction] = shortcuts[index];
            const bool pressed = (current.Gamepad.wButtons & mask) != 0;
            const bool was_pressed = (previous.Gamepad.wButtons & mask) != 0;
            auto* const repeat = repeat_states[index];
            if (!pressed) {
                *repeat = {};
                continue;
            }
            repeat->was_pressed = true;
            repeat->next_repeat_ms = now_ms + kRepeatInitialDelayMs;
            if (!was_pressed) {
                ExecuteImmediateAction(
                    runtime,
                    (GamepadRouting() && GamepadRouting()->dpad_action
                        ? static_cast<GamepadAction>(GamepadRouting()->dpad_action(static_cast<int>(direction)))
                        : SelectGameplayDpadAction(direction)));
            }
        }
        return;
    }
    DispatchRepeatedDpad(
        (current.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_UP) != 0,
        &runtime->dpad_repeat.up,
        VK_UP,
        now_ms);
    DispatchRepeatedDpad(
        (current.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_DOWN) != 0,
        &runtime->dpad_repeat.down,
        VK_DOWN,
        now_ms);
    if (runtime->dpad_navigation_mode ==
        GamepadDpadNavigationMode::system_menu) {
        DispatchRepeatedRoleSwitchOrDpad(
            (current.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) != 0,
            &runtime->dpad_repeat.left,
            false,
            VK_LEFT,
            now_ms);
        DispatchRepeatedRoleSwitchOrDpad(
            (current.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) != 0,
            &runtime->dpad_repeat.right,
            true,
            VK_RIGHT,
            now_ms);
        return;
    }
    DispatchRepeatedDpad(
        (current.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) != 0,
        &runtime->dpad_repeat.left,
        VK_LEFT,
        now_ms);
    DispatchRepeatedDpad(
        (current.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) != 0,
        &runtime->dpad_repeat.right,
        VK_RIGHT,
        now_ms);
}

void UpdateAnalogSticks(
    GamepadRuntime* const runtime,
    const XINPUT_STATE& current,
    const GamepadInputContext context,
    const DWORD now_ms) {
    if (!runtime) {
        return;
    }
    if (runtime->standalone_menu.visible) {
        ReleaseGameplayHolds(runtime);
        const auto stick = BuildGamepadAnalogStick(
            current.Gamepad.sThumbLX,
            current.Gamepad.sThumbLY,
            XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
        DispatchUiStickNavigation(&runtime->menu_stick_repeat, stick, now_ms);
        return;
    }
    if (context != GamepadInputContext::gameplay) {
        ReleaseGameplayHolds(runtime);
        return;
    }

    const auto left_stick = BuildGamepadAnalogStick(
        current.Gamepad.sThumbLX,
        current.Gamepad.sThumbLY,
        XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
    const auto right_stick = BuildGamepadAnalogStick(
        current.Gamepad.sThumbRX,
        current.Gamepad.sThumbRY,
        XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
    const bool analog_active =
        left_stick.magnitude > 0.0F || right_stick.magnitude > 0.0F;
    if ((analog_active || runtime->combat_analog_navigation_active) &&
        (runtime->last_combat_ui_query_tick == 0 ||
         now_ms - runtime->last_combat_ui_query_tick >=
             kCombatUiQueryIntervalMs)) {
        RefreshCombatAnalogUiState(runtime, now_ms);
    }
    if (!analog_active) {
        if (ShouldCenterGamepadCombatWheel(
                runtime->combat_action_wheel_visible,
                runtime->combat_wheel_sector,
                left_stick.magnitude)) {
            DispatchCombatWheelSelection(runtime, left_stick);
        }
        if (runtime->combat_analog_navigation_active) {
            ReleaseGameplayHolds(runtime);
            runtime->modern_controls = {};
            runtime->combat_stick_repeat = {};
            return;
        }
        runtime->combat_action_wheel_visible = false;
        runtime->combat_wheel_sector = GamepadCombatWheelSector::none;
        runtime->combat_stick_repeat = {};
        runtime->last_combat_ui_query_tick = 0;
    } else if (runtime->combat_analog_navigation_active) {
        ReleaseGameplayHolds(runtime);
        runtime->modern_controls = {};
        if (runtime->combat_action_wheel_visible) {
            runtime->combat_stick_repeat = {};
            DispatchCombatWheelSelection(runtime, left_stick);
        } else {
            runtime->combat_wheel_sector =
                GamepadCombatWheelSector::none;
            DispatchUiStickNavigation(&runtime->combat_stick_repeat, left_stick, now_ms);
        }
        return;
    }

    if (GetRuntimeState().GamepadModernControls()) {
        runtime->hold_w = false;
        runtime->hold_a = false;
        runtime->hold_s = false;
        runtime->hold_d = false;
        runtime->modern_controls.movement = left_stick;
        runtime->modern_controls.camera = right_stick;
        runtime->modern_controls.active = true;
        return;
    }
    runtime->modern_controls = {};
    const auto axes = BuildGamepadDigitalAxes(
        current.Gamepad.sThumbLX,
        current.Gamepad.sThumbLY,
        XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
    SetHeldKey(axes.up, kKeyCodeW, &runtime->hold_w);
    SetHeldKey(axes.left, kKeyCodeA, &runtime->hold_a);
    SetHeldKey(axes.down, kKeyCodeS, &runtime->hold_s);
    SetHeldKey(axes.right, kKeyCodeD, &runtime->hold_d);
}

void UpdateConnectionState(
    GamepadRuntime* const runtime,
    const bool connected) {
    if (!runtime || runtime->connected == connected) {
        return;
    }
    runtime->connected = connected;
    GetRuntimeState().SetGamepadConnected(connected);
    LogGamepadEvent(connected ? "connected=1" : "connected=0");
    if (connected) {
        return;
    }
    ResetSystemMenuState(runtime);
    runtime->context = GamepadInputContext::gameplay;
    runtime->previous_state = {};
    runtime->standalone_menu = {};
    runtime->last_menu_ui_query_tick = 0;
    runtime->menu_stick_repeat = {};
    runtime->dpad_navigation_mode =
        GamepadDpadNavigationMode::gameplay_shortcuts;
    runtime->dpad_repeat = {};
    runtime->combat_stick_repeat = {};
    runtime->combat_wheel_sector = GamepadCombatWheelSector::none;
    runtime->combat_analog_navigation_active = false;
    runtime->combat_action_wheel_visible = false;
    runtime->last_combat_ui_query_tick = 0;
    runtime->button_repeat = {};
    runtime->combat_substitution = {};
    ReleaseDirectKeyboardHolds(runtime);
    ReleaseGameplayHolds(runtime);
}

}  // namespace

namespace {

void TickGamepadInputCore(bool route_to_game) {
    auto& state = GetRuntimeState();
    auto& runtime = GetGamepadRuntime();

    if (!state.GamepadEnabled()) {
        runtime.vr_ui_chord.Reset();
        TryConsumeFourPartyGamepadY(false, false);
        ReleaseDirectKeyboardHolds(&runtime);
        ReleaseGameplayHolds(&runtime);
        UpdateConnectionState(&runtime, false);
        RequestGamepadCursorHidden(&runtime, false);
        state.SetGamepadContext(GamepadInputContext::gameplay);
        return;
    }
    XINPUT_STATE current{};
    if (!ReadGamepadState(&current)) {
        runtime.vr_ui_chord.Reset();
        TryConsumeFourPartyGamepadY(false, false);
        UpdateConnectionState(&runtime, false);
        RequestGamepadCursorHidden(&runtime, false);
        state.SetGamepadContext(GamepadInputContext::gameplay);
        return;
    }

    UpdateConnectionState(&runtime, true);
    const bool input_activity = HasGamepadInputActivity(
            current.Gamepad.wButtons,
            current.Gamepad.bLeftTrigger,
            current.Gamepad.bRightTrigger,
            current.Gamepad.sThumbLX,
            current.Gamepad.sThumbLY,
            current.Gamepad.sThumbRX,
            current.Gamepad.sThumbRY,
            XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE,
            XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE,
            kTriggerThreshold);
    if (!runtime.vr_input_gate.Accept(route_to_game && VrGamepadInputAllowed(), input_activity)) {
        runtime.vr_ui_chord.Reset();
        TryConsumeFourPartyGamepadY(false, false);
        ReleaseDirectKeyboardHolds(&runtime);
        ReleaseGameplayHolds(&runtime);
        runtime.previous_state = current;
        runtime.button_repeat = {};
        runtime.dpad_repeat = {};
        runtime.menu_stick_repeat = {};
        runtime.combat_stick_repeat = {};
        runtime.combat_substitution = {};
        if (!route_to_game) RequestGamepadCursorHidden(&runtime, false);
        return;
    }
    if (input_activity) {
        runtime.last_gamepad_activity_tick = GetTickCount();
        RequestGamepadCursorHidden(&runtime, true);
    } else {
        ApplyGamepadCursorVisibility(&runtime);
    }
    const auto mapping = state.GetGamepadMapping();
    const DWORD now_ms = GetTickCount();
    if (VrEnabled()) {
        const auto chord = runtime.vr_ui_chord.Update(current.Gamepad.wButtons, now_ms);
        current.Gamepad.wButtons = chord.buttons;
        if (chord.toggle) ToggleVrUi();
    } else {
        runtime.vr_ui_chord.Reset();
    }
    const XINPUT_STATE previous = runtime.previous_state;

    SynchronizeSystemMenuShellVisibility(&runtime);
    // Query standalone menu roots rather than walking the entire UI tree. Refresh on
    // every input transition so the first press after opening/closing a standalone menu
    // cannot be routed to a gameplay shortcut during the polling interval.
    if (runtime.last_menu_ui_query_tick == 0 ||
        current.dwPacketNumber != previous.dwPacketNumber ||
        now_ms - runtime.last_menu_ui_query_tick >= kStandaloneMenuQueryIntervalMs) {
        RefreshStandaloneMenuState(&runtime, now_ms);
    }
    UpdateMappedButtons(&runtime, current, previous, mapping, now_ms);
    auto context = DetermineContext(runtime);
    UpdateDpadNavigation(&runtime, current, previous, context, now_ms);
    context = DetermineContext(runtime);
    UpdateAnalogSticks(&runtime, current, context, now_ms);

    if (context != runtime.context) {
        LogGamepadEvent(std::string("context=") + ToString(context));
        runtime.context = context;
    }
    state.SetGamepadContext(context);
    runtime.previous_state = current;
}

}  // namespace

void OfficialTickGamepadInput(bool route_to_game) {
    TickGamepadInputCore(route_to_game);
}

void OfficialGetGamepadModernControlState(GamepadModernControlState* out) noexcept {
    if (out) *out = GetGamepadRuntime().modern_controls;
}

void OfficialNotifyMouseInputActivity() noexcept {
    auto& runtime = GetGamepadRuntime();
    if (runtime.cursor_hide_requested &&
        GetTickCount() - runtime.last_gamepad_activity_tick <
            kGamepadToMouseDebounceMs) {
        return;
    }
    RequestGamepadCursorHidden(&runtime, false);
}

void OfficialRefreshGamepadCursorForClient() noexcept {
    ApplyGamepadCursorVisibility(&GetGamepadRuntime());
}

bool OfficialShouldSuppressNativeCursor() noexcept {
    const auto& runtime = GetGamepadRuntime();
    return runtime.cursor_hide_requested || runtime.native_cursor_suppressed;
}

bool InstallOfficialGamepadHost(const GamepadHostBridge* bridge) {
    if (!bridge) return false;
    host = bridge;
    return true;
}
}  // namespace pal4::inject
