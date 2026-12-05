// SPDX-License-Identifier: MIT
#pragma once
#include <pal4mods/official_features.h>

// Optional extension of Pal4GraphicsV1. The original prefix and interface ID
// remain unchanged; check struct_size before accessing the extension.
typedef struct Pal4VideoOperationsV1 {
    uint32_t struct_size;
    void* context;
    int32_t (PAL4_MOD_CALL *update)(void* context);
    void (PAL4_MOD_CALL *draw)(void* context, const int32_t rect[4]);
    void (PAL4_MOD_CALL *close)(void* context);
    int32_t (PAL4_MOD_CALL *has_texture)(void* context);
} Pal4VideoOperationsV1;

enum Pal4VideoOutcomeV1 {
    PAL4_VIDEO_INACTIVE = 0,
    PAL4_VIDEO_DRAWN = 1,
    PAL4_VIDEO_ENDED = 2
};

typedef struct Pal4GraphicsVideoV1 {
    Pal4GraphicsV1 base;
    int32_t (PAL4_MOD_CALL *render_video)(const Pal4VideoOperationsV1* ops,
        int32_t active, const int32_t rect[4]);
    int32_t (PAL4_MOD_CALL *settings)(int32_t* msaa_level, int32_t* scaling_mode);
} Pal4GraphicsVideoV1;
