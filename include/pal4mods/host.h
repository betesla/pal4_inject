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
    PAL4_MOD_EVENT_RENDER = 4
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
} Pal4ModEventV1;

// Payload strings are UTF-8 and remain valid until the callback returns.
// A nonzero return consumes a before-key event or rejects a before-setting
// event. Frame and render events are observational.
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
    // Optional extension used by the versioned official engine adapters.
    // Check struct_size before dereferencing this member.
    int32_t (PAL4_MOD_CALL *offer_feature)(void* context, uint32_t interface_id,
                                         const void* table, uint32_t size);
} Pal4ModHostV1;

#define PAL4_MOD_HOST_V1_BASE_SIZE offsetof(Pal4ModHostV1, offer_feature)

// Export exactly pal4_mod_register_v1. Return 1 after successful registration.
// The table and context remain valid for the game session.
typedef int32_t (PAL4_MOD_CALL *Pal4ModRegisterV1)(const Pal4ModHostV1* host);

#ifdef __cplusplus
}
#endif
#endif
