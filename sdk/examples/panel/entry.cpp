// SPDX-License-Identifier: MIT
#include <pal4mods/host.h>

#include <cstring>

namespace {
int32_t PAL4_MOD_CALL OnSetting(void* userdata, const Pal4ModEventV1* event) {
    auto& host = *static_cast<const Pal4ModHostV1*>(userdata);
    if (event->struct_size >= PAL4_MOD_EVENT_V1_BASE_SIZE && event->key &&
        std::strcmp(event->key, "intensity") == 0) {
        host.log(host.context, 0, "SDK panel example applied intensity.");
    }
    return 0;
}
}

extern "C" int32_t PAL4_MOD_CALL pal4_mod_register_v1(const Pal4ModHostV1* host) {
    if (!host || host->abi_version != PAL4_MOD_ABI_VERSION ||
        host->struct_size < PAL4_MOD_HOST_V1_BASE_SIZE) {
        return 0;
    }
    return host->subscribe(host->context, PAL4_MOD_EVENT_SETTING, PAL4_MOD_AFTER,
                           OnSetting, const_cast<Pal4ModHostV1*>(host));
}
