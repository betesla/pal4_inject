#pragma once
// Private, same-build bridge between the official gamepad DLL and host.
// It exposes game operations, never owns or copies host runtime state.
#include "pal4mods/gamepad_routing.h"
#include "pal4mods/gamepad_motion.h"
#include "gamepad_runtime.h"
#include "cegui_bindings.h"
#include "input_hooks.h"
#include "gamepad_control_hooks.h"
#include "four_party_combat.h"
#include "ui_snapshot_runtime.h"
#include "vr_runtime.h"


namespace pal4::inject {
struct GamepadMenuView {
    bool main_pages[7];
    bool sub_pages[6];
    std::uint32_t current_main_page;
    bool has_current_main_page;
};
struct GamepadHostBridge {
    std::uintptr_t (*main_base)();
    void (*set_main_base)(std::uintptr_t);
    bool (*logging)();
    void (*log)(const char*, std::size_t);
    void (*error)(const char*, std::size_t);
    bool (*modern)();
    bool (*enabled)();
    void (*mapping)(std::uint8_t*);
    std::uint32_t (*entry)();
    void (*connected)(bool);
    void (*context)(GamepadInputContext);
    bool (*cegui)(CeguiBindings*, char*, std::size_t);
    bool (*dispatch_key)(std::uint32_t, bool, bool, char*, std::size_t, bool*);
    decltype(&VrEnabled) vr_enabled;
    decltype(&VrGamepadInputAllowed) vr_input_allowed;
    decltype(&DispatchVrKeyboardInput) vr_key;
    decltype(&ToggleVrUi) vr_toggle;
    decltype(&CycleGamepadCameraDistance) cycle_camera;
    decltype(&TryConsumeFourPartyGamepadY) four_party_y;
    bool (*shell_visible)(bool*, char*, std::size_t);
    bool (*navigation)(GamepadNavigationUiState*, char*, std::size_t);
    bool (*combat_navigation)(CombatNavigationUiState*, char*, std::size_t);
    bool (*menu_navigation)(GamepadMenuView*, char*, std::size_t);
    bool (*standalone_menu)(StandaloneGamepadMenuState*, char*, std::size_t);
    bool (*combat_action)(CombatActionButton, char*, std::size_t);
    bool (*role_switch)(bool, char*, std::size_t);
    bool (*trade_switch)(bool, char*, std::size_t);
};
bool InstallOfficialGamepadHost(const GamepadHostBridge*);
void OfficialTickGamepadInput(bool);
void OfficialGetGamepadModernControlState(GamepadModernControlState*) noexcept;
void OfficialNotifyMouseInputActivity() noexcept;
void OfficialRefreshGamepadCursorForClient() noexcept;
bool OfficialShouldSuppressNativeCursor() noexcept;
struct GamepadOwnedSettings {
    bool modern = true, invert_x = false, invert_y = false, preserve_camera = false;
    float sensitivity = 120.0f, run_threshold = 0.62f, fast_run_threshold = 0.88f;
};
GamepadOwnedSettings CurrentGamepadSettings();
void BindGamepadSettingsHost(const Pal4ModHostV1*);
bool ReadOfficialGamepadSettings(GamepadOwnedSettings*);
struct GamepadRuntimeExtension {
    Pal4GamepadRoutingV1 routing;
    bool (*install)(const GamepadHostBridge*);
    void (*tick)(bool);
    void (*modern_state)(GamepadModernControlState*);
    void (*mouse_activity)();
    void (*refresh_cursor)();
    bool (*suppress_cursor)();
    bool (*settings)(GamepadOwnedSettings*);
    const Pal4GamepadMotionPolicyV1* motion;
};
}
