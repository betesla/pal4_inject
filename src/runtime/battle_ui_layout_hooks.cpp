#include "battle_ui_layout_hooks.h"

#include <cstddef>
#include <cstdint>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "pal4inject/ida_addresses.h"
#include "feature_providers.h"
#include "runtime_state.h"

namespace pal4::inject {
namespace {

using SetProperties4C2550Fn = int (__thiscall*)(void*, int, int);
using UiShowCombatHintFn = int (__fastcall*)(void*, void*, const char*, int, int, int, int);
using RenderTextAndImageFn = void (__thiscall*)(void*, int);

constexpr std::ptrdiff_t kRenderObjectPositionXOffset = 0x1C;
constexpr std::ptrdiff_t kRenderObjectPositionYOffset = 0x20;
SetProperties4C2550Fn g_original_combat_console_set_image_position = nullptr;
UiShowCombatHintFn g_original_combat_console_set_image_position_2 = nullptr;
UiShowCombatHintFn g_original_ui_show_combat_result = nullptr;
RenderTextAndImageFn g_original_render_text_and_image = nullptr;

std::uintptr_t MainModuleBase() {
    auto& state = GetRuntimeState();
    std::uintptr_t base = state.MainModuleBase();
    if (base == 0) {
        base = reinterpret_cast<std::uintptr_t>(GetModuleHandleA(nullptr));
        state.SetMainModuleBase(base);
    }
    return base;
}

void* ResolveRuntimeData(const std::uint32_t ida_ea) {
    const auto base = MainModuleBase();
    if (base == 0) {
        return nullptr;
    }
    return reinterpret_cast<void*>(ida::ResolveRuntimeAddress(base, ida_ea));
}

int* ReadGameConfigPointer() {
    auto* config_ptr_address =
        static_cast<int**>(ResolveRuntimeData(ida::kGameConfigGlobal));
    return config_ptr_address ? *config_ptr_address : nullptr;
}

float* FloatField(void* const object, const std::ptrdiff_t offset) {
    if (!object) {
        return nullptr;
    }
    return reinterpret_cast<float*>(static_cast<unsigned char*>(object) + offset);
}

struct RenderTextAndImagePatchState {
    bool applied = false;
    float original_x = 0.0F;
    float original_y = 0.0F;
};

void ApplyRenderTextAndImageViewportTransform(void* object, RenderTextAndImagePatchState& patch) {
    const auto* const provider = WidescreenProvider();
    const auto renderer_mode = GetRuntimeState().GetHookMode(HookId::cegui_renderer_constructor_2);
    if (!provider || !object || renderer_mode == HookMode::observe_only || renderer_mode == HookMode::mirror_compare) {
        return;
    }
    const auto* const config = ReadGameConfigPointer();
    const auto image_base = MainModuleBase();
    const auto vtable = *reinterpret_cast<const std::uintptr_t*>(object);
    if (!config || !image_base || vtable < image_base) return;
    const auto vtable_rva = static_cast<std::uint32_t>(vtable - image_base);
    if (!provider->battle_overlay_candidate(vtable_rva)) return;

    float* const x = FloatField(object, kRenderObjectPositionXOffset);
    float* const y = FloatField(object, kRenderObjectPositionYOffset);
    patch.original_x = *x;
    patch.original_y = *y;
    float target_x = *x;
    float target_y = *y;
    if (provider->battle_overlay_position(config[0], config[1],
            vtable_rva, *x, *y, &target_x, &target_y)) {
        *x = target_x;
        *y = target_y;
        patch.applied = true;
    }
}

void RestoreRenderTextAndImageViewportTransform(
    void* const object,
    const RenderTextAndImagePatchState& patch_state) {
    if (!object || !patch_state.applied) {
        return;
    }

    if (float* const x = FloatField(object, kRenderObjectPositionXOffset)) {
        *x = patch_state.original_x;
    }
    if (float* const y = FloatField(object, kRenderObjectPositionYOffset)) {
        *y = patch_state.original_y;
    }
}

int __fastcall Hook_SetProperties4C2550(
    void* self,
    void*,
    int x_bits,
    int y_bits) {
    auto& state = GetRuntimeState();
    state.IncrementHookCall(HookId::combat_console_set_image_position);

    if (!g_original_combat_console_set_image_position) {
        state.SetHookError(
            HookId::combat_console_set_image_position,
            "original SetProperties_4C2550 trampoline is null");
        state.SetLastError(
            "original SetProperties_4C2550 trampoline is null");
        return 0;
    }

    const int result = g_original_combat_console_set_image_position(self, x_bits, y_bits);
    state.ClearHookError(HookId::combat_console_set_image_position);
    return result;
}

int __fastcall Hook_UiShowCombatHint(
    void* self,
    void*,
    const char* text,
    const int a2,
    const int a3,
    const int a4,
    const int a5) {
    auto& state = GetRuntimeState();
    state.IncrementHookCall(HookId::combat_console_set_image_position_2);

    if (!g_original_combat_console_set_image_position_2) {
        state.SetHookError(
            HookId::combat_console_set_image_position_2,
            "original ui_showCombatHint trampoline is null");
        state.SetLastError(
            "original ui_showCombatHint trampoline is null");
        return 0;
    }

    const int result =
        g_original_combat_console_set_image_position_2(self, nullptr, text, a2, a3, a4, a5);
    state.ClearHookError(HookId::combat_console_set_image_position_2);
    return result;
}

int __fastcall Hook_UiShowCombatHint2(
    void* self,
    void*,
    const char* text,
    const int a2,
    const int a3,
    const int a4,
    const int a5) {
    auto& state = GetRuntimeState();
    state.IncrementHookCall(HookId::ui_show_combat_result);

    if (!g_original_ui_show_combat_result) {
        state.SetHookError(
            HookId::ui_show_combat_result,
            "original ui_showCombatHint2 trampoline is null");
        state.SetLastError("original ui_showCombatHint2 trampoline is null");
        return 0;
    }

    const int result =
        g_original_ui_show_combat_result(self, nullptr, text, a2, a3, a4, a5);
    state.ClearHookError(HookId::ui_show_combat_result);
    return result;
}

void __fastcall Hook_RenderTextAndImage(
    void* self,
    void*,
    const int arg1) {
    auto& state = GetRuntimeState();
    state.IncrementHookCall(HookId::render_text_and_image);

    if (!g_original_render_text_and_image) {
        state.SetHookError(
            HookId::render_text_and_image,
            "original RenderTextAndImage trampoline is null");
        state.SetLastError("original RenderTextAndImage trampoline is null");
        return;
    }

    const HookMode mode = state.GetHookMode(HookId::render_text_and_image);
    RenderTextAndImagePatchState patch_state{};
    if (mode != HookMode::observe_only && mode != HookMode::mirror_compare) {
        ApplyRenderTextAndImageViewportTransform(self, patch_state);
    }

    g_original_render_text_and_image(self, arg1);
    RestoreRenderTextAndImageViewportTransform(self, patch_state);
    state.ClearHookError(HookId::render_text_and_image);
}

}  // namespace

void* GetBattleUiLayoutReplacementForHook(const HookId id) {
    switch (id) {
    case HookId::combat_console_set_image_position:
        return reinterpret_cast<void*>(&Hook_SetProperties4C2550);
    case HookId::combat_console_set_image_position_2:
        return reinterpret_cast<void*>(&Hook_UiShowCombatHint);
    case HookId::ui_show_combat_result:
        return reinterpret_cast<void*>(&Hook_UiShowCombatHint2);
    case HookId::render_text_and_image:
        return reinterpret_cast<void*>(&Hook_RenderTextAndImage);
    default:
        return nullptr;
    }
}

void SetBattleUiLayoutOriginalTrampoline(const HookId id, void* trampoline) {
    switch (id) {
    case HookId::combat_console_set_image_position:
        g_original_combat_console_set_image_position =
            reinterpret_cast<SetProperties4C2550Fn>(trampoline);
        break;
    case HookId::combat_console_set_image_position_2:
        g_original_combat_console_set_image_position_2 =
            reinterpret_cast<UiShowCombatHintFn>(trampoline);
        break;
    case HookId::ui_show_combat_result:
        g_original_ui_show_combat_result =
            reinterpret_cast<UiShowCombatHintFn>(trampoline);
        break;
    case HookId::render_text_and_image:
        g_original_render_text_and_image =
            reinterpret_cast<RenderTextAndImageFn>(trampoline);
        break;
    default:
        break;
    }
}

}  // namespace pal4::inject
