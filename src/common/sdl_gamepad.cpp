#include "pal4inject/sdl_gamepad.h"
#include <cstring>

namespace pal4::inject {
SdlGamepad::~SdlGamepad() {
    if (gamepad_) SDL_CloseGamepad(gamepad_);
    if (initialized_) SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}
bool SdlGamepad::Read(XINPUT_STATE* const state) {
    if (!state) return false;
    if (!initialized_) {
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
            return false;
        }
        initialized_ = true;
        SDL_SetGamepadEventsEnabled(false);
        SDL_SetJoystickEventsEnabled(false);
    }
    // Pump device discovery without consuming the host window's Win32 queue.
    SDL_PumpEvents();
    SDL_UpdateGamepads();
    if (gamepad_ && !SDL_GamepadConnected(gamepad_)) {
        SDL_CloseGamepad(gamepad_);
        gamepad_ = nullptr;
        previous_ = {};
        // Report a disconnect before selecting another device, so callers
        // release held inputs and do not merge two controllers into one sample.
        return false;
    }
    if (!gamepad_) {
        int count = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&count);
        for (int i = 0; ids && i < count && !gamepad_; ++i) {
            gamepad_ = SDL_OpenGamepad(ids[i]);
        }
        SDL_free(ids);
    }
    if (!gamepad_) return false;
    auto* const gamepad = gamepad_;
    const auto button = [gamepad](SDL_GamepadButton id) {
        return SDL_GetGamepadButton(gamepad, id);
    };
    const auto axis = [gamepad](SDL_GamepadAxis id) {
        return SDL_GetGamepadAxis(gamepad, id);
    };
    const auto invert = [](Sint16 value) -> SHORT {
        return value == -32768 ? 32767 : static_cast<SHORT>(-value);
    };
    const auto trigger = [](Sint16 value) -> BYTE {
        return static_cast<BYTE>((value > 0 ? value : 0) * 255 / 32767);
    };
    XINPUT_STATE sample{};
    const auto set = [&](SDL_GamepadButton id, WORD mask) {
        if (button(id)) sample.Gamepad.wButtons |= mask;
    };
    set(SDL_GAMEPAD_BUTTON_SOUTH, XINPUT_GAMEPAD_A);
    set(SDL_GAMEPAD_BUTTON_EAST, XINPUT_GAMEPAD_B);
    set(SDL_GAMEPAD_BUTTON_WEST, XINPUT_GAMEPAD_X);
    set(SDL_GAMEPAD_BUTTON_NORTH, XINPUT_GAMEPAD_Y);
    set(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, XINPUT_GAMEPAD_LEFT_SHOULDER);
    set(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER);
    set(SDL_GAMEPAD_BUTTON_BACK, XINPUT_GAMEPAD_BACK);
    set(SDL_GAMEPAD_BUTTON_START, XINPUT_GAMEPAD_START);
    set(SDL_GAMEPAD_BUTTON_LEFT_STICK, XINPUT_GAMEPAD_LEFT_THUMB);
    set(SDL_GAMEPAD_BUTTON_RIGHT_STICK, XINPUT_GAMEPAD_RIGHT_THUMB);
    set(SDL_GAMEPAD_BUTTON_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP);
    set(SDL_GAMEPAD_BUTTON_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_DOWN);
    set(SDL_GAMEPAD_BUTTON_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT);
    set(SDL_GAMEPAD_BUTTON_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT);
    sample.Gamepad.sThumbLX = axis(SDL_GAMEPAD_AXIS_LEFTX);
    sample.Gamepad.sThumbLY = invert(axis(SDL_GAMEPAD_AXIS_LEFTY));
    sample.Gamepad.sThumbRX = axis(SDL_GAMEPAD_AXIS_RIGHTX);
    sample.Gamepad.sThumbRY = invert(axis(SDL_GAMEPAD_AXIS_RIGHTY));
    sample.Gamepad.bLeftTrigger = trigger(axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
    sample.Gamepad.bRightTrigger = trigger(axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
    sample.dwPacketNumber = previous_.dwPacketNumber;
    if (std::memcmp(&sample.Gamepad, &previous_.Gamepad,
                    sizeof(sample.Gamepad)) != 0) {
        ++sample.dwPacketNumber;
    }
    previous_ = sample;
    *state = sample;
    return true;
}

}  // namespace pal4::inject
