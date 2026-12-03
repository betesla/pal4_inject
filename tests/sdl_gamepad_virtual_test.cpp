#include "pal4inject/sdl_gamepad.h"
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL line %d: %s (%s)\n", __LINE__, #x, SDL_GetError()); return 1; } } while (false)

int main() {
    CHECK(SDL_Init(SDL_INIT_GAMEPAD));
    int existing = 0;
    auto* ids = SDL_GetGamepads(&existing);
    SDL_free(ids);
    if (existing) {
        std::puts("SKIP: disconnect physical gamepads for deterministic virtual-device test");
        SDL_Quit();
        return 0;
    }
    SDL_VirtualJoystickDesc desc{};
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
    desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
    desc.name = "PAL4 virtual gamepad";
    const auto id = SDL_AttachVirtualJoystick(&desc);
    CHECK(id != 0);
    SDL_Joystick* joystick = SDL_OpenJoystick(id);
    CHECK(joystick);
    {
        pal4::inject::SdlGamepad reader;
        XINPUT_STATE sample{};
        CHECK(reader.Read(&sample));
        CHECK(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, true));
        CHECK(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_DPAD_UP, true));
        CHECK(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTY, -24000));
        CHECK(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 32767));
        CHECK(reader.Read(&sample));
        CHECK((sample.Gamepad.wButtons & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_UP)) == (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_UP));
        CHECK(sample.Gamepad.sThumbLY == 24000);
        CHECK(sample.Gamepad.bLeftTrigger == 255);
        auto packet = sample.dwPacketNumber;
        CHECK(reader.Read(&sample));
        CHECK(sample.dwPacketNumber == packet);
        CHECK(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, false));
        CHECK(reader.Read(&sample));
        CHECK(!(sample.Gamepad.wButtons & XINPUT_GAMEPAD_A));
        CHECK(sample.dwPacketNumber != packet);
        CHECK(SDL_DetachVirtualJoystick(id));
        CHECK(!reader.Read(&sample));
        const auto replacement = SDL_AttachVirtualJoystick(&desc);
        CHECK(replacement != 0);
        CHECK(reader.Read(&sample));
        CHECK(!(sample.Gamepad.wButtons & XINPUT_GAMEPAD_A));
        CHECK(SDL_DetachVirtualJoystick(replacement));
    }
    SDL_CloseJoystick(joystick);
    SDL_Quit();
    std::puts("SDL virtual gamepad regression passed");
    return 0;
}
