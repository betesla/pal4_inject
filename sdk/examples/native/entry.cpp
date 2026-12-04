// SPDX-License-Identifier: MIT
#include <pal4mods/host.h>

namespace {
struct ExampleState {
    const Pal4ModHostV1* host = nullptr;
    bool logged = false;
} state;

int32_t PAL4_MOD_CALL OnFrame(void* userdata, const Pal4ModEventV1*) {
    auto& example = *static_cast<ExampleState*>(userdata);
    if (!example.logged) {
        example.host->log(example.host->context, 0, "Native SDK example received a game frame.");
        example.logged = true;
    }
    return 0;
}
}

extern "C" int32_t PAL4_MOD_CALL pal4_mod_register_v1(const Pal4ModHostV1* host) {
    if (!host || host->abi_version != PAL4_MOD_ABI_VERSION ||
        host->struct_size < PAL4_MOD_HOST_V1_BASE_SIZE) {
        return 0;
    }
    state.host = host;
    return host->subscribe(host->context, PAL4_MOD_EVENT_FRAME, PAL4_MOD_AFTER, OnFrame, &state);
}
