#pragma once

#include <pal4inject/types.h>
#include <pal4inject/vr_settings.h>

// Private Win32 bridge shared by the host and the independently built MOD. No CRT objects or owning pointers cross the DLL boundary.
namespace pal4::inject {
struct RenderHostV1 {
    std::uint32_t size;
    std::uintptr_t image_base;
    bool hosted;
    void (*log)(const char*);
    void (*hook_called)(HookId);
    bool (*hook_active)(HookId);
    std::uint32_t (*game_state)();
    bool (*overlay_open)();
    void (*overlay_draw)(void* device, void* window);
    void (*overlay_invalidate)(void* device);
    void (*overlay_shutdown)(void* device);
    void (*render_event)(std::uint32_t phase);
};

using ReportField = void (*)(void* context, const char* key, const char* value);
struct VrRenderAdapter {
    void (*configure)(const RenderHostV1*, const VrSettings*);
    void (*initialize)();
    bool (*wants_proxy)();
    bool (*enabled)();
    bool (*hotkey)(unsigned, std::uintptr_t, std::intptr_t);
    void (*toggle_ui)();
    bool (*allow_input)();
    bool (*keyboard)(std::uint32_t, bool);
    void* (*replacement)(HookId);
    void (*set_original)(HookId, void*);
    void (*status)(ReportField, void*);
};
} // namespace pal4::inject
