#include "camera_pitch.h"

#include <cstdint>
#include "pal4inject/camera_pitch_guard.h"

#include "pal4inject/sdl_gamepad.h"
#include "pal4mods/official_features.h"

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

}  // namespace

const Pal4GamepadV1& LegacyGamepadImplementation() noexcept {
    static const Pal4GamepadV1 implementation{
        sizeof(Pal4GamepadV1), &ReadGamepad, &InstallGamepadCameraPitch, &ClampCameraPitchAngle,
    };
    return implementation;
}

}  // namespace pal4::inject
