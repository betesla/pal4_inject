// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// One draw only. Arrays are tightly packed XYZ triples in bind space.
// Preserve vertex count, topology and lifetime. Leave output null to pass through.
// Output must remain valid until the next SKIN_MESH event on the same thread.
typedef struct Pal4SkinMeshV1 {
    uint32_t struct_size, count;
    uintptr_t instance, geometry;
    const float* positions;
    const float* normals;
    const float* output;
    const float* output_normals;
} Pal4SkinMeshV1;
