// SPDX-License-Identifier: MIT
#ifndef PAL4MODS_UI_LAYOUT_H
#define PAL4MODS_UI_LAYOUT_H

#include <pal4mods/host.h>

#ifdef __cplusplus
extern "C" {
#endif

enum Pal4ModUiGeometryFlags {
    PAL4_MOD_UI_VISIBLE = 1u,
    PAL4_MOD_UI_CLIPPED_BY_PARENT = 2u
};

enum Pal4ModUiGeometryMask {
    PAL4_MOD_UI_POSITION_X = 1u,
    PAL4_MOD_UI_POSITION_Y = 2u,
    PAL4_MOD_UI_SIZE_X = 4u,
    PAL4_MOD_UI_SIZE_Y = 8u,
    PAL4_MOD_UI_MAX_SIZE_X = 16u,
    PAL4_MOD_UI_MAX_SIZE_Y = 32u,
    PAL4_MOD_UI_CLIP = 64u
};

enum Pal4ModUiLayoutFlags {
    PAL4_MOD_UI_LAYOUT_EXPANDED = 1u
};

typedef struct Pal4ModUiDimensionV1 {
    float scale;
    float offset;
} Pal4ModUiDimensionV1;

typedef struct Pal4ModUiGeometryV1 {
    uint32_t struct_size;
    uint32_t flags;
    uint64_t window_id;
    // Logical units. x/y are relative to the parent. absolute_x/y are
    // relative to the active GUI sheet's coordinate space.
    float x;
    float y;
    float absolute_x;
    float absolute_y;
    float width;
    float height;
    float parent_width;
    float parent_height;
    // Unresolved dimensions preserve the original scale and offset.
    Pal4ModUiDimensionV1 position_x;
    Pal4ModUiDimensionV1 position_y;
    Pal4ModUiDimensionV1 size_x;
    Pal4ModUiDimensionV1 size_y;
    Pal4ModUiDimensionV1 maximum_x;
    Pal4ModUiDimensionV1 maximum_y;
} Pal4ModUiGeometryV1;

typedef struct Pal4ModUiV1 {
    uint32_t struct_size;
    // Use an exact game UI name (e.g. CombatRoleState/PanelRoleState)
    // or its full slash-separated path from the current GUI sheet.
    // Return 1 on success. Missing/inactive nodes return 0.
    int32_t (PAL4_MOD_CALL *read)(uint64_t scope, const char* path,
                                 Pal4ModUiGeometryV1* geometry);
    // Set only fields selected by mask, against window_id from read().
    // Returns 1 when changed, 0 when unchanged or unavailable.
    int32_t (PAL4_MOD_CALL *write)(uint64_t scope, const char* path,
                                  const Pal4ModUiGeometryV1* geometry, uint32_t mask);
} Pal4ModUiV1;

// Payload of PAL4_MOD_EVENT_UI_LAYOUT. The game UI thread delivers BEFORE
// and then AFTER. Listeners within each phase run in player-configured order.
// The scope and table access are valid only during this layout dispatch.
typedef struct Pal4ModUiLayoutEventV1 {
    uint32_t struct_size;
    uint32_t flags;
    uint64_t scope;
    uint32_t pixel_width;
    uint32_t pixel_height;
    float logical_width;
    float logical_height;
    float horizontal_padding;
    const Pal4ModUiV1* ui;
} Pal4ModUiLayoutEventV1;

#ifdef __cplusplus
}
#endif
#endif
