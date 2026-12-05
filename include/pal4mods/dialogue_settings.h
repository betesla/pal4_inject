// SPDX-License-Identifier: MIT
#ifndef PAL4MODS_DIALOGUE_SETTINGS_H
#define PAL4MODS_DIALOGUE_SETTINGS_H

#include <pal4mods/official_features.h>

// Optional extension of the original dialogue provider. The DLL owns the
// resolved gain and handles its live setting changes.
typedef struct Pal4DialogueSettingsV1 {
    Pal4DialogueVolumeV1 base;
    float (PAL4_MOD_CALL *current_gain)(void);
} Pal4DialogueSettingsV1;

#endif
