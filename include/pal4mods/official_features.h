// SPDX-License-Identifier: MIT
#ifndef PAL4MODS_OFFICIAL_FEATURES_H
#define PAL4MODS_OFFICIAL_FEATURES_H

#include <pal4mods/host.h>

enum Pal4OfficialFeatureId {
    PAL4_FEATURE_BORDERLESS_V1 = 1,
    PAL4_FEATURE_DIALOGUE_V1 = 2,
    PAL4_FEATURE_CAMERA_PITCH_V1 = 3,
    PAL4_FEATURE_GRAPHICS_V1 = 4,
    PAL4_FEATURE_FOUR_PARTY_V1 = 5,
    PAL4_FEATURE_GAMEPATCH_V1 = 6,
    PAL4_FEATURE_CS_V1 = 7,
    PAL4_FEATURE_GAMEPAD_V1 = 8,
    PAL4_FEATURE_WIDESCREEN_V1 = 9,
    PAL4_FEATURE_STEAMVR_V1 = 10
};

// Tables are immutable and remain available until the game exits.
// Output strings are NUL-terminated UTF-8 when capacity is nonzero.
typedef struct Pal4BorderlessV1 {
    uint32_t struct_size;
    int32_t (PAL4_MOD_CALL *force_windowed)(int32_t native_fullscreen);
    int32_t (PAL4_MOD_CALL *apply)(const char* requested_monitor, char* summary_utf8, uint32_t capacity);
} Pal4BorderlessV1;

typedef struct Pal4DialogueVolumeV1 {
    uint32_t struct_size;
    int32_t (PAL4_MOD_CALL *apply_gain)(void* audio, uint32_t sample_id,
                                      float multiplier, char* error_utf8, uint32_t capacity);
    int32_t (PAL4_MOD_CALL *is_voice)(const char* resource);
    int32_t (PAL4_MOD_CALL *key_step)(uint32_t message, uint32_t key,
                                     int32_t auto_repeat, int32_t* direction);
    float (PAL4_MOD_CALL *step_gain)(float gain, int32_t direction);
    void (PAL4_MOD_CALL *show_osd)(float gain);
    int32_t (PAL4_MOD_CALL *snapshot_osd)(float* gain, float* opacity);
} Pal4DialogueVolumeV1;

typedef struct Pal4CameraPitchV1 {
    uint32_t struct_size;
    int32_t (PAL4_MOD_CALL *install)(uintptr_t image_base, char* error_utf8, uint32_t capacity);
    float (PAL4_MOD_CALL *clamp)(float angle);
} Pal4CameraPitchV1;

typedef struct Pal4GraphicsV1 {
    uint32_t struct_size;
    int32_t (PAL4_MOD_CALL *requested_msaa)(int32_t level);
    int32_t (PAL4_MOD_CALL *choose_msaa)(int32_t level, int32_t supported_type,
                                       int32_t* applied_type, int32_t* quality);
    int32_t (PAL4_MOD_CALL *video_rect)(int32_t mode, int32_t screen_width, int32_t screen_height,
                                      int32_t video_width, int32_t video_height, int32_t out_xywh[4]);
} Pal4GraphicsV1;

typedef struct Pal4FourPartyHostV1 {
    uint32_t struct_size;
    uintptr_t image_base;
    void (PAL4_MOD_CALL *log)(const char* message);
    int32_t (PAL4_MOD_CALL *enabled)(void);
    int32_t (PAL4_MOD_CALL *save_enabled)(int32_t enabled);
    int32_t (PAL4_MOD_CALL *widescreen_viewport)(void);
} Pal4FourPartyHostV1;

typedef struct Pal4FourPartyV1 {
    uint32_t struct_size;
    int32_t (PAL4_MOD_CALL *install)(const Pal4FourPartyHostV1* host, char* error_utf8, uint32_t capacity);
    int32_t (PAL4_MOD_CALL *change)(int32_t enabled);
    int32_t (PAL4_MOD_CALL *input)(uint32_t message, uintptr_t key, intptr_t data);
    int32_t (PAL4_MOD_CALL *controller_y)(int32_t pressed, int32_t just_pressed);
    int32_t (PAL4_MOD_CALL *owns_layout)(const void* panel);
} Pal4FourPartyV1;

typedef struct Pal4GamepatchV1 {
    uint32_t struct_size;
    uint32_t (PAL4_MOD_CALL *find)(const wchar_t* game_root, const char* resource, int32_t text,
                                  wchar_t* destination, uint32_t capacity);
} Pal4GamepatchV1;

typedef struct Pal4CsV1 {
    uint32_t struct_size;
    int32_t (PAL4_MOD_CALL *select_text_mode)(uintptr_t image_base, uint32_t* actual);
} Pal4CsV1;

typedef struct Pal4GamepadSampleV1 {
    uint32_t packet;
    uint16_t buttons;
    uint8_t left_trigger;
    uint8_t right_trigger;
    int16_t left_x;
    int16_t left_y;
    int16_t right_x;
    int16_t right_y;
} Pal4GamepadSampleV1;

typedef struct Pal4GamepadV1 {
    uint32_t struct_size;
    int32_t (PAL4_MOD_CALL *read)(Pal4GamepadSampleV1* sample);
} Pal4GamepadV1;

typedef struct Pal4WideProfileV1 {
    const char* id;
    const char* root;
    int32_t pillarbox;
    uint32_t rule_count;
} Pal4WideProfileV1;

typedef struct Pal4WideRuleV1 {
    const char* debug_name;
    const char* window_name;
    const char* fallback_window;
    int32_t horizontal_mode;
    int32_t allow_outside_parent;
    float horizontal_padding_factor;
    float widescreen_y_offset;
    int32_t managed_by_four_party;
} Pal4WideRuleV1;

typedef struct Pal4WidescreenV1 {
    uint32_t struct_size;
    uint32_t (PAL4_MOD_CALL *profile_count)(void);
    int32_t (PAL4_MOD_CALL *profile)(uint32_t index, Pal4WideProfileV1* profile);
    int32_t (PAL4_MOD_CALL *rule)(uint32_t profile_index, uint32_t rule_index, Pal4WideRuleV1* rule);
} Pal4WidescreenV1;

#endif
