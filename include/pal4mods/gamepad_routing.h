// SPDX-License-Identifier: MIT
#pragma once
#include <pal4mods/official_features.h>

// Optional routing extension. Enum values use the existing PAL4 gamepad
// action/context/button definitions. Old V1 providers remain supported.
typedef struct Pal4GamepadRoutingV1 {
    Pal4GamepadV1 base;
    int32_t (PAL4_MOD_CALL *context)(int32_t gameplay, int32_t system_menu, int32_t standalone);
    int32_t (PAL4_MOD_CALL *action)(int32_t button, int32_t configured, int32_t context,
                                    int32_t combat_navigation, int32_t combat_wheel);
    int32_t (PAL4_MOD_CALL *dpad_mode)(int32_t context, int32_t system_menu,
                                       int32_t menu_navigation, int32_t combat_navigation);
    int32_t (PAL4_MOD_CALL *dpad_action)(int32_t direction);
} Pal4GamepadRoutingV1;
