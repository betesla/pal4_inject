#include "camera_pitch.h"
#include "gamepad_host_bridge.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include "pal4inject/camera_pitch_guard.h"

#include "pal4inject/sdl_gamepad.h"
#include "pal4mods/official_features.h"
#include "pal4mods/gamepad_routing.h"
#include "pal4inject/gamepad.h"

namespace pal4::inject {
namespace {

std::int32_t PAL4_MOD_CALL ReadGamepad(Pal4GamepadSampleV1* sample) {
    if (!sample) return 0;
    *sample = {};
    try {
        // This provider is retained until process exit. Avoid SDL teardown
        // from a DLL detach callback while the loader lock is held.
        static auto* const gamepad = new SdlGamepad;
        XINPUT_STATE state{};
        if (!gamepad->Read(&state)) return 0;
        sample->packet = state.dwPacketNumber;
        sample->buttons = state.Gamepad.wButtons;
        sample->left_trigger = state.Gamepad.bLeftTrigger;
        sample->right_trigger = state.Gamepad.bRightTrigger;
        sample->left_x = state.Gamepad.sThumbLX;
        sample->left_y = state.Gamepad.sThumbLY;
        sample->right_x = state.Gamepad.sThumbRX;
        sample->right_y = state.Gamepad.sThumbRY;
        return 1;
    } catch (...) {
        return 0;
    }
}

std::int32_t PAL4_MOD_CALL Context(std::int32_t gameplay, std::int32_t system_menu, std::int32_t standalone) {
    return static_cast<std::int32_t>(ResolveGamepadInputContext(gameplay != 0, system_menu != 0, standalone != 0));
}
std::int32_t PAL4_MOD_CALL Action(std::int32_t button, std::int32_t configured, std::int32_t context,
                                 std::int32_t combat_navigation, std::int32_t combat_wheel) {
    return static_cast<std::int32_t>(ResolveGamepadActionForContext(static_cast<Xbox360Button>(button),
        static_cast<GamepadAction>(configured), static_cast<GamepadInputContext>(context), combat_navigation != 0, combat_wheel != 0));
}
std::int32_t PAL4_MOD_CALL DpadMode(std::int32_t context, std::int32_t system_menu,
                                   std::int32_t menu_navigation, std::int32_t combat_navigation) {
    return static_cast<std::int32_t>(SelectGamepadDpadNavigationMode(static_cast<GamepadInputContext>(context),
        system_menu != 0, menu_navigation != 0, combat_navigation != 0));
}
std::int32_t PAL4_MOD_CALL DpadAction(std::int32_t direction) {
    return static_cast<std::int32_t>(SelectGameplayDpadAction(static_cast<GamepadDpadDirection>(direction)));
}

const Pal4ModHostV1* settings_host = nullptr;

}  // namespace

void BindGamepadSettingsHost(const Pal4ModHostV1* host) { settings_host = host; }
bool ReadOfficialGamepadSettings(GamepadOwnedSettings* out) {
    if (!out || !settings_host || !settings_host->get_setting) return false;
    *out = {};
    const auto read = [](const char* key, char (&buffer)[64]) {
        const auto size = settings_host->get_setting(settings_host->context, key, buffer, sizeof(buffer));
        return size > 0 && size <= sizeof(buffer);
    };
    char value[64]{};
    if (read("modern_controls", value)) out->modern = std::strcmp(value, "true") == 0;
    if (read("invert_camera_x", value)) out->invert_x = std::strcmp(value, "true") == 0;
    if (read("invert_camera_y", value)) out->invert_y = std::strcmp(value, "true") == 0;
    if (read("preserve_free_camera", value)) out->preserve_camera = std::strcmp(value, "true") == 0;
    if (read("camera_sensitivity", value)) out->sensitivity = std::strtof(value, nullptr);
    if (read("run_threshold", value)) out->run_threshold = std::strtof(value, nullptr);
    if (read("fast_run_threshold", value)) out->fast_run_threshold = std::strtof(value, nullptr);
    return true;
}

const Pal4GamepadV1& LegacyGamepadImplementation() noexcept {
    static const GamepadRuntimeExtension implementation{
        {{sizeof(GamepadRuntimeExtension), &ReadGamepad, &InstallGamepadCameraPitch, &ClampCameraPitchAngle},
         &Context, &Action, &DpadMode, &DpadAction},
        &InstallOfficialGamepadHost, &OfficialTickGamepadInput, &OfficialGetGamepadModernControlState,
        &OfficialNotifyMouseInputActivity, &OfficialRefreshGamepadCursorForClient, &OfficialShouldSuppressNativeCursor,
        &ReadOfficialGamepadSettings,
    };
    return implementation.routing.base;
}

}  // namespace pal4::inject
