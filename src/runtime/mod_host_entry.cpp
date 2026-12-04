#include "mod_session.h"

#include <d3d9.h>
#include <d3d9on12.h>
#include <mutex>

#include "bootstrap.h"
#include "vr_runtime.h"

namespace {
bool g_ready = false;
}

extern "C" BOOL WINAPI Pal4StartModHost(HMODULE system_d3d9) {
    static std::once_flag initialize;
    try {
        std::call_once(initialize, [system_d3d9] {
            if (pal4::inject::StartModSession(system_d3d9)) {
                pal4::inject::RuntimeBootstrapThread(nullptr);
                g_ready = true;
            }
        });
        return g_ready ? TRUE : FALSE;
    } catch (...) {
        // The module may already own callbacks; leave it loaded for this session.
        return pal4::inject::IsModSession() ? TRUE : FALSE;
    }
}

extern "C" IDirect3D9* WINAPI Pal4ModCreateD3D9(UINT sdk) {
    const auto system = pal4::inject::ModSystemD3d9();
    if (!g_ready || !system || !pal4::inject::VrWantsProxyD3d9On12()) {
        return nullptr;
    }

    using Factory = IDirect3D9* (WINAPI*)(UINT, D3D9ON12_ARGS*, UINT);
    const auto factory = reinterpret_cast<Factory>(GetProcAddress(system, "Direct3DCreate9On12"));
    if (!factory) {
        return nullptr;
    }
    D3D9ON12_ARGS arguments{};
    arguments.Enable9On12 = TRUE;
    return factory(sdk, &arguments, 1);
}
