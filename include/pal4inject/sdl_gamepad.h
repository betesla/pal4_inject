#pragma once
#include <windows.h>
#include <xinput.h>
#include <SDL3/SDL.h>

namespace pal4::inject {
// Owns one SDL standard-layout controller and reacquires after unplugging.
class SdlGamepad {
public:
    ~SdlGamepad();
    SdlGamepad() = default;
    SdlGamepad(const SdlGamepad&) = delete;
    SdlGamepad& operator=(const SdlGamepad&) = delete;
    bool Read(XINPUT_STATE* state);
private:
    SDL_Gamepad* gamepad_ = nullptr;
    bool initialized_ = false;
    XINPUT_STATE previous_{};
};
}
