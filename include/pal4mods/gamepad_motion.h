// SPDX-License-Identifier: MIT
#pragma once

#include <pal4mods/host.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Pal4GamepadMovementPlanV1 {
    float direction_x;
    float direction_z;
    int32_t mode;
    float speed_multiplier;
    float animation_multiplier;
} Pal4GamepadMovementPlanV1;

typedef struct Pal4GamepadCameraDeltaV1 {
    float yaw;
    float pitch;
} Pal4GamepadCameraDeltaV1;

// Optional policy table of the official gamepad provider's private runtime
// extension. Game readings go in; only desired game commands come out.
typedef struct Pal4GamepadMotionPolicyV1 {
    uint32_t struct_size;
    void (PAL4_MOD_CALL *movement)(float yaw, float target_x, float target_z,
                                  float magnitude, float delta_seconds,
                                  Pal4GamepadMovementPlanV1* out);
    int32_t (PAL4_MOD_CALL *camera)(float stick_x, float stick_y,
                                   float delta_seconds, Pal4GamepadCameraDeltaV1* out);
    float (PAL4_MOD_CALL *distance)(float current, float mode_default);
    int32_t (PAL4_MOD_CALL *suppress_recenter)(int32_t replacement_active,
                                              int32_t auto_recenter,
                                              int32_t gamepad_enabled,
                                              int32_t yaw_tracked);
    int32_t (PAL4_MOD_CALL *preserve_script_camera)(void);
} Pal4GamepadMotionPolicyV1;

#ifdef __cplusplus
}
#endif
