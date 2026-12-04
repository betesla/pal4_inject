#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "bootstrap.h"
#include "crash_handler.h"
#include "feature_providers.h"
#include "../official/legacy_features.h"

namespace {

HANDLE g_ready_event_handle = nullptr;

DWORD WINAPI StartLegacyRuntime(void* instance) {
    using namespace pal4::inject;
    PublishFeatureInterface(PAL4_FEATURE_BORDERLESS_V1, &LegacyBorderlessImplementation());
    PublishFeatureInterface(PAL4_FEATURE_DIALOGUE_V1, &LegacyDialogueImplementation());
    PublishFeatureInterface(PAL4_FEATURE_CAMERA_PITCH_V1, &LegacyCameraPitchImplementation());
    PublishFeatureInterface(PAL4_FEATURE_GRAPHICS_V1, &LegacyGraphicsImplementation());
    PublishFeatureInterface(PAL4_FEATURE_FOUR_PARTY_V1, &LegacyFourPartyImplementation());
    PublishFeatureInterface(PAL4_FEATURE_GAMEPATCH_V1, &LegacyGamepatchImplementation());
    PublishFeatureInterface(PAL4_FEATURE_CS_V1, &LegacyCsImplementation());
    PublishFeatureInterface(PAL4_FEATURE_GAMEPAD_V1, &LegacyGamepadImplementation());
    PublishFeatureInterface(PAL4_FEATURE_WIDESCREEN_V1, &LegacyWidescreenImplementation());
    PublishFeatureInterface(PAL4_FEATURE_STEAMVR_V1, &LegacySteamVrImplementation());
    return RuntimeBootstrapThread(instance);
}

}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        char ready_event_name[64];
        wsprintfA(ready_event_name, "Local\\PAL4InjectReady_%lu", GetCurrentProcessId());
        g_ready_event_handle = CreateEventA(nullptr, TRUE, FALSE, ready_event_name);
        HANDLE thread = CreateThread(nullptr, 0, &StartLegacyRuntime, instance, 0, nullptr);
        if (thread) {
            CloseHandle(thread);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        pal4::inject::UninstallCrashCapture();
        if (g_ready_event_handle) {
            CloseHandle(g_ready_event_handle);
            g_ready_event_handle = nullptr;
        }
    }
    return TRUE;
}
