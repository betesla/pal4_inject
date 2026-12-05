#include "vr_runtime.h"

#include "../official/steamvr/render_adapter.h"
#include "feature_providers.h"
#include "input_hooks.h"
#include "mod_overlay.h"
#include "mod_session.h"
#include "pal4inject/ida_addresses.h"
#include "runtime_state.h"

#include <d3d9.h>
#include <pal4mods/host.h>

namespace pal4::inject {
namespace {
const VrRenderAdapter* Adapter() {
    const auto* provider = SteamVrProvider();
    return provider ? static_cast<const VrRenderAdapter*>(provider->render_adapter) : nullptr;
}

bool IsInstalledReplacement(HookId id) {
    for (const auto& hook : GetRuntimeState().CopyHookStatuses()) {
        if (hook.id == id)
            return hook.installed && (hook.mode == HookMode::replace_with_fallback || hook.mode == HookMode::replace_strict);
    }
    return false;
}

// Present/reset are host events even in a pure install with no renderer MOD.
int (__cdecl *present_original)(void*) = nullptr;
int (__cdecl *release_original)() = nullptr;
IDirect3DDevice9* CurrentDevice() {
    const auto address = ida::ResolveRuntimeAddress(GetRuntimeState().MainModuleBase(), ida::kVrD3d9DeviceGlobal);
    return *reinterpret_cast<IDirect3DDevice9**>(address);
}

int __cdecl DesktopPresent(void* camera) {
    GetRuntimeState().IncrementHookCall(HookId::vr_show_raster);
    DispatchModEvent(PAL4_MOD_EVENT_RENDER, PAL4_MOD_BEFORE);
    if (ModOverlayCapturesInput()) {
        auto* device = CurrentDevice();
        D3DDEVICE_CREATION_PARAMETERS params{};
        if (device && SUCCEEDED(device->GetCreationParameters(&params))) {
            const bool opened = SUCCEEDED(device->BeginScene());
            RenderModOverlay(device, params.hFocusWindow);
            if (opened) device->EndScene();
        }
    }
    const int result = present_original ? present_original(camera) : 0;
    DispatchModEvent(PAL4_MOD_EVENT_RENDER, PAL4_MOD_AFTER);
    return result;
}

int __cdecl DesktopRelease() {
    GetRuntimeState().IncrementHookCall(HookId::vr_device_release);
    InvalidateModOverlay(CurrentDevice());
    return release_original ? release_original() : 0;
}
} // namespace

void ConfigureVr(const VrSettings& settings) {
    const auto* adapter = Adapter();
    if (!adapter) return;
    static const RenderHostV1 services{
        sizeof(RenderHostV1), GetRuntimeState().MainModuleBase(), IsModSession(),
        [](const char* text) { GetRuntimeState().AppendEventLog(text); },
        [](HookId id) { GetRuntimeState().IncrementHookCall(id); }, IsInstalledReplacement, ReadCurrentPalivEntry,
        ModOverlayCapturesInput,
        [](void* device, void* window) { RenderModOverlay(static_cast<IDirect3DDevice9*>(device), static_cast<HWND>(window)); },
        [](void* device) { InvalidateModOverlay(static_cast<IDirect3DDevice9*>(device)); },
        [](void* device) { ShutdownModOverlay(static_cast<IDirect3DDevice9*>(device)); },
        [](std::uint32_t phase) { DispatchModEvent(PAL4_MOD_EVENT_RENDER, phase); }
    };
    adapter->configure(&services, &settings);
}

void InitializeVrGraphicsFactory() { if (auto* api = Adapter()) api->initialize(); }
bool VrWantsProxyD3d9On12() noexcept { const auto* api = Adapter(); return api && api->wants_proxy(); }
bool VrEnabled() { const auto* api = Adapter(); return api && api->enabled(); }
bool HandleVrHotkey(unsigned message, std::uintptr_t key, std::intptr_t flags) {
    const auto* api = Adapter(); return api && api->hotkey(message, key, flags);
}
void ToggleVrUi() { if (auto* api = Adapter()) api->toggle_ui(); }
bool VrGamepadInputAllowed() { const auto* api = Adapter(); return !api || api->allow_input(); }
bool DispatchVrKeyboardInput(std::uint32_t key, bool up) { const auto* api = Adapter(); return api && api->keyboard(key, up); }
bool IsVrHook(HookId id) { const auto* api = Adapter(); return api && api->replacement(id); }

void* GetVrReplacementForHook(HookId id) {
    if (const auto* api = Adapter()) return api->replacement(id);
    if (id == HookId::vr_show_raster) return reinterpret_cast<void*>(&DesktopPresent);
    if (id == HookId::vr_device_release) return reinterpret_cast<void*>(&DesktopRelease);
    return nullptr;
}
void SetVrOriginalTrampoline(HookId id, void* trampoline) {
    if (const auto* api = Adapter()) { api->set_original(id, trampoline); return; }
    if (id == HookId::vr_show_raster) present_original = reinterpret_cast<decltype(present_original)>(trampoline);
    if (id == HookId::vr_device_release) release_original = reinterpret_cast<decltype(release_original)>(trampoline);
}
std::map<std::string, std::string> VrStatusFields() {
    std::map<std::string, std::string> result{{"vr_requested","0"},{"vr_active","0"},{"vr_mode","off"}};
    if (const auto* api = Adapter()) api->status([](void* ctx, const char* key, const char* value){
        (*static_cast<decltype(result)*>(ctx))[key] = value;
    }, &result);
    return result;
}
} // namespace pal4::inject
