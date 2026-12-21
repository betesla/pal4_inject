// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// Local space XYZW quaternion and translation; writable only during BEFORE.
// Keep id and parent unchanged. The engine's animation data is never modified.
typedef struct Pal4BoneV1 {
    int32_t id, parent;
    float q[4], t[3];
} Pal4BoneV1;

typedef struct Pal4SkeletonPoseV1 {
    uint32_t struct_size, count;
    uintptr_t instance, clip; // opaque non-owning identities; may be reused
    float seconds;
    Pal4BoneV1* bones; // frame scratch space; don't store or free
} Pal4SkeletonPoseV1;
