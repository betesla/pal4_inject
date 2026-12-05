#include "../legacy_features.h"
#include "layout.h"

#include <cstdint>

namespace {

std::int32_t PAL4_MOD_CALL OnUiLayout(void*, const Pal4ModEventV1* event) {
    if (event && event->struct_size >= PAL4_MOD_EVENT_V1_PAYLOAD_SIZE && event->payload) {
        pal4::inject::widescreen::ApplyLayout(*static_cast<const Pal4ModUiLayoutEventV1*>(event->payload));
    }
    return 0;
}

}  // namespace

extern "C" std::int32_t PAL4_MOD_CALL pal4_mod_register_v1(const Pal4ModHostV1* host) {
    if (!host || host->abi_version != PAL4_MOD_ABI_VERSION ||
        host->struct_size < PAL4_MOD_HOST_V1_FEATURE_SIZE || !host->offer_feature || !host->subscribe) {
        return 0;
    }
    const auto& implementation = pal4::inject::LegacyWidescreenImplementation();
    return host->subscribe(host->context, PAL4_MOD_EVENT_UI_LAYOUT, PAL4_MOD_AFTER, &OnUiLayout, nullptr) &&
        host->offer_feature(host->context, PAL4_FEATURE_WIDESCREEN_V1, &implementation, sizeof(implementation));
}
