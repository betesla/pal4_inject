#pragma once

#include "pal4inject/gamepad.h"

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

}  // namespace pal4::inject
