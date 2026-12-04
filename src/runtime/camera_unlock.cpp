#include "camera_unlock.h"
#include "feature_providers.h"
#include "runtime_state.h"

namespace pal4::inject {

bool ApplyCameraPitchUnlockPatch(std::string* error) {
    const auto* provider = GamepadProvider();
    if (!provider) return true;
    char message[256]{};
    auto& state = GetRuntimeState();
    const bool ok = provider->install_camera_pitch(state.MainModuleBase(), message, sizeof(message)) != 0;
    if (error) *error = message;
    if (ok) state.AppendEventLog("camera_pitch_unlock_patch=1 range=+/-89 vertical_scale=horizontal");
    return ok;
}

}  // namespace pal4::inject
