// SPDX-License-Identifier: MIT
#ifndef PAL4MODS_OFFICIAL_VR_H
#define PAL4MODS_OFFICIAL_VR_H

#include <pal4mods/host.h>

typedef struct Pal4SteamVrSession Pal4SteamVrSession;

enum Pal4SteamVrTextureType {
    PAL4_STEAMVR_TEXTURE_D3D11 = 0,
    PAL4_STEAMVR_TEXTURE_D3D12 = 1
};

typedef struct Pal4SteamVrDeviceV1 {
    int32_t diagnostic;
    int32_t adapter_index;
    char name_utf8[256];
} Pal4SteamVrDeviceV1;

typedef struct Pal4SteamVrFrameStatsV1 {
    float display_frequency;
    float compositor_interval_ms;
    float compositor_gpu_ms;
    uint32_t reprojection_flags;
    int32_t motion_smoothing;
    int32_t input_available;
} Pal4SteamVrFrameStatsV1;

typedef struct Pal4SteamVrPoseV1 {
    float m[3][4];
} Pal4SteamVrPoseV1;

// All calls run on the game thread. A successful initialize is required before
// frame, eye and input calls. The caller owns output buffers and textures.
typedef struct Pal4SteamVrV1 {
    uint32_t struct_size;
    Pal4SteamVrSession* (PAL4_MOD_CALL *create)(void);
    void (PAL4_MOD_CALL *release)(Pal4SteamVrSession* session);
    int32_t (PAL4_MOD_CALL *initialize)(Pal4SteamVrSession* session, const wchar_t* api_path,
        Pal4SteamVrDeviceV1* device, char* error_utf8, uint32_t capacity);
    int32_t (PAL4_MOD_CALL *wait_frame)(Pal4SteamVrSession* session, int32_t recenter,
        int32_t* quit_requested, char* error_utf8, uint32_t capacity);
    int32_t (PAL4_MOD_CALL *submit)(Pal4SteamVrSession* session, void* left, void* right,
        int32_t texture_type, char* error_utf8, uint32_t capacity);
    int32_t (PAL4_MOD_CALL *show_panel)(Pal4SteamVrSession* session, void* texture,
        int32_t theater, int32_t story, float distance, float width, char* error_utf8, uint32_t capacity);
    void (PAL4_MOD_CALL *hide_panel)(Pal4SteamVrSession* session);
    void (PAL4_MOD_CALL *clear_frame)(Pal4SteamVrSession* session);
    void (PAL4_MOD_CALL *recommended_size)(const Pal4SteamVrSession* session, uint32_t* width, uint32_t* height);
    int32_t (PAL4_MOD_CALL *input_available)(const Pal4SteamVrSession* session);
    void (PAL4_MOD_CALL *frame_stats)(const Pal4SteamVrSession* session, Pal4SteamVrFrameStatsV1* stats);
    void (PAL4_MOD_CALL *relative_head)(const Pal4SteamVrSession* session, float max_translation,
        Pal4SteamVrPoseV1* pose);
    void (PAL4_MOD_CALL *eye_to_head)(const Pal4SteamVrSession* session, int32_t eye, Pal4SteamVrPoseV1* pose);
    void (PAL4_MOD_CALL *projection_raw)(const Pal4SteamVrSession* session, int32_t eye, float out_lrtb[4]);
    // Optional private renderer extension; earlier hosts ignore this tail.
    const void* render_adapter;
} Pal4SteamVrV1;

#endif
