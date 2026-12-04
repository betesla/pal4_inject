#include "legacy_features.h"

extern "C" int32_t PAL4_MOD_CALL pal4_mod_register_v1(const Pal4ModHostV1* host) {
    if (!host || host->abi_version != PAL4_MOD_ABI_VERSION ||
        host->struct_size < sizeof(Pal4ModHostV1) || !host->offer_feature) {
        return 0;
    }
    const auto& implementation = pal4::inject::PAL4_FEATURE_IMPLEMENTATION();
    return host->offer_feature(host->context, PAL4_FEATURE_ID, &implementation, sizeof(implementation));
}
