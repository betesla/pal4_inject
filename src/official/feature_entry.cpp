#include "legacy_features.h"
#ifdef PAL4_FEATURE_GAMEPAD_CONFIG
#include "gamepad_host_bridge.h"
#endif

#ifdef PAL4_FEATURE_GRAPHICS_CONFIG
namespace pal4::inject { void BindGraphicsSettingsHost(const Pal4ModHostV1*); }
#endif
extern "C" int32_t PAL4_MOD_CALL pal4_mod_register_v1(const Pal4ModHostV1* host) {
    if (!host || host->abi_version != PAL4_MOD_ABI_VERSION ||
        host->struct_size < PAL4_MOD_HOST_V1_FEATURE_SIZE || !host->offer_feature) {
        return 0;
    }
#ifdef PAL4_MOD_REGISTER_HOOK
    if (!pal4::inject::PAL4_MOD_REGISTER_HOOK(host)) return 0;
#endif
#ifdef PAL4_FEATURE_GAMEPAD_CONFIG
    pal4::inject::BindGamepadSettingsHost(host);
#endif
#ifdef PAL4_FEATURE_GRAPHICS_CONFIG
    pal4::inject::BindGraphicsSettingsHost(host);
#endif
    const auto& implementation = pal4::inject::PAL4_FEATURE_IMPLEMENTATION();
    return host->offer_feature(host->context, PAL4_FEATURE_ID, &implementation, implementation.struct_size);
}
