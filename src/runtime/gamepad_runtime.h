#pragma once

#include "pal4inject/gamepad.h"
#include "pal4mods/gamepad_motion.h"

namespace pal4::inject {

struct GamepadModernControlState {
    GamepadAnalogStick movement{};
    GamepadAnalogStick camera{};
    bool active = false;
};

void TickGamepadInput(bool route_to_game);
GamepadModernControlState GetGamepadModernControlState() noexcept;
void NotifyMouseInputActivity() noexcept;
void RefreshGamepadCursorForClient() noexcept;
bool ShouldSuppressNativeCursor() noexcept;

Pal4GamepadMovementPlanV1 PlanGamepadMovement(
    float yaw, float target_x, float target_z, float magnitude, float delta_seconds);
bool PlanGamepadCamera(float stick_x, float stick_y, float delta_seconds, Pal4GamepadCameraDeltaV1& out);
float PlanGamepadCameraDistance(float current, float mode_default);
bool ShouldSuppressGamepadRecenter(bool replacement_active, bool auto_recenter,
                                  bool gamepad_enabled, bool yaw_tracked);
bool ShouldPreserveGamepadScriptCamera();

}  // namespace pal4::inject
