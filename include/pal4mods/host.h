// SPDX-License-Identifier: MIT
#ifndef PAL4MODS_HOST_H
#define PAL4MODS_HOST_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#define PAL4_MOD_CALL __cdecl
#else
#define PAL4_MOD_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define PAL4_MOD_ABI_VERSION 1u
#define PAL4_MOD_REGISTER_V1 "pal4_mod_register_v1"

enum Pal4ModEventId {
    PAL4_MOD_EVENT_FRAME = 1,
    PAL4_MOD_EVENT_KEY = 2,
    PAL4_MOD_EVENT_SETTING = 3,
    PAL4_MOD_EVENT_RENDER = 4,
    // Both phases on the game's input/UI thread; payload in ui_layout.h.
    PAL4_MOD_EVENT_UI_LAYOUT = 5,
    // AFTER once, on the game's input thread before the first FRAME event.
    PAL4_MOD_EVENT_SESSION_READY = 6,
    // BEFORE once, on synchronous host startup after MOD activation.
    PAL4_MOD_EVENT_BOOTSTRAP = 7,
    // BEFORE matrix composition, borrowed local transforms in skeleton_pose.h.
    PAL4_MOD_EVENT_SKELETON_POSE = 8,
    PAL4_MOD_EVENT_SKIN_MESH = 9,
    // BEFORE, synchronous on the script thread. key is the complete ASCII P4M: query.
    PAL4_MOD_EVENT_SCRIPT_QUERY = 10
};

enum Pal4ModPhase {
    PAL4_MOD_BEFORE = 1,
    PAL4_MOD_AFTER = 2
};

typedef struct Pal4ModEventV1 {
    uint32_t struct_size;
    uint32_t event_id;
    uint32_t phase;
    int32_t code;
    int32_t value;
    const char* key;
    const char* json;
    // Optional event-specific data. Check struct_size before reading it.
    const void* payload;
} Pal4ModEventV1;

#define PAL4_MOD_EVENT_V1_BASE_SIZE offsetof(Pal4ModEventV1, payload)
#define PAL4_MOD_EVENT_V1_PAYLOAD_SIZE (PAL4_MOD_EVENT_V1_BASE_SIZE + sizeof(void*))

// Strings and payload data are borrowed for the duration of the callback.
// Strings use UTF-8. Listeners for each phase run in the player's MOD order
// and then in registration order within each MOD.
// A nonzero return consumes a before-key event or rejects a before-setting
// event. For a script query, the first nonzero return answers true; no such
// answer means false. Other events ignore the return value.
typedef int32_t (PAL4_MOD_CALL *Pal4ModCallbackV1)(
    void* userdata, const Pal4ModEventV1* event);

typedef struct Pal4ModHostV1 {
    uint32_t struct_size;
    uint32_t abi_version;
    void* context;
    void (PAL4_MOD_CALL *log)(void* context, uint32_t level, const char* message);
    // claim reserves a capability listed in the signed MOD manifest's claims.
    // claim and subscribe return 1 on success and are registration-time calls.
    int32_t (PAL4_MOD_CALL *claim)(void* context, const char* capability);
    int32_t (PAL4_MOD_CALL *subscribe)(void* context, uint32_t event_id,
        uint32_t phase, Pal4ModCallbackV1 callback, void* userdata);
    // Returns required UTF-8 bytes including NUL, or 0 for an absent value.
    uint32_t (PAL4_MOD_CALL *get_setting)(void* context, const char* key,
        char* destination, uint32_t capacity);
    // Optional versioned engine adapter registration. The widescreen V1
    // adapter is public for signed native MODs declaring feature=widescreen;
    // other feature IDs remain reserved for official adapters.
    // Check struct_size before dereferencing this member.
    int32_t (PAL4_MOD_CALL *offer_feature)(void* context, uint32_t interface_id,
                                         const void* table, uint32_t size);
    // Optional v1 extension. A session snapshot, available starting at
    // PAL4_MOD_EVENT_BOOTSTRAP. Returns 0 during registration and for IDs
    // not admitted to this session, including disabled or failed MODs.
    int32_t (PAL4_MOD_CALL *is_mod_active)(void* context, const char* id);
} Pal4ModHostV1;

#define PAL4_MOD_HOST_V1_BASE_SIZE offsetof(Pal4ModHostV1, offer_feature)
#define PAL4_MOD_HOST_V1_FEATURE_SIZE offsetof(Pal4ModHostV1, is_mod_active)
#define PAL4_MOD_HOST_V1_ACTIVE_SIZE (PAL4_MOD_HOST_V1_FEATURE_SIZE + sizeof(((Pal4ModHostV1*)0)->is_mod_active))

// Export exactly pal4_mod_register_v1. Return 1 after successful registration.
// The table and context remain valid for the game session.
typedef int32_t (PAL4_MOD_CALL *Pal4ModRegisterV1)(const Pal4ModHostV1* host);

#ifdef __cplusplus
}
#endif
#endif
