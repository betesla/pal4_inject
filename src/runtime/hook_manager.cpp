#include "hook_manager.h"
#include "mod_session.h"

#include <algorithm>
#include <cstring>
#include <limits>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "input_hooks.h"
#include "pal4inject/hook_inventory.h"
#include "pal4inject/ida_addresses.h"
#include "runtime_state.h"
#include "vr_runtime.h"
#include "x86_trampoline.h"

namespace pal4::inject {
namespace {

std::string FormatWindowsError(const DWORD code) {
    char* buffer = nullptr;
    const DWORD size = FormatMessageA(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        code,
        0,
        reinterpret_cast<LPSTR>(&buffer),
        0,
        nullptr);
    std::string text;
    if (size && buffer) {
        text.assign(buffer, size);
        LocalFree(buffer);
    } else {
        text = "Windows error " + std::to_string(code);
    }
    while (!text.empty() && (text.back() == '\r' || text.back() == '\n' || text.back() == ' ')) {
        text.pop_back();
    }
    return text;
}

bool WriteJumpPatch(
    void* target,
    void* destination,
    const std::size_t patch_span,
    std::string* error) {
    if (patch_span < 5) {
        if (error) {
            *error = "patch span must be at least 5 bytes";
        }
        return false;
    }

    const auto delta = reinterpret_cast<std::intptr_t>(destination) -
        (reinterpret_cast<std::intptr_t>(target) + 5);
    if (delta < std::numeric_limits<std::int32_t>::min() ||
        delta > std::numeric_limits<std::int32_t>::max()) {
        if (error) {
            *error = "detour destination is out of 32-bit relative jump range";
        }
        return false;
    }

    DWORD old_protect = 0;
    if (!VirtualProtect(target, patch_span, PAGE_EXECUTE_READWRITE, &old_protect)) {
        if (error) {
            *error = "VirtualProtect failed: " + FormatWindowsError(GetLastError());
        }
        return false;
    }

    auto* patch = static_cast<unsigned char*>(target);
    patch[0] = 0xE9;
    *reinterpret_cast<std::int32_t*>(patch + 1) = static_cast<std::int32_t>(delta);
    for (std::size_t i = 5; i < patch_span; ++i) {
        patch[i] = 0x90;
    }
    FlushInstructionCache(GetCurrentProcess(), target, patch_span);

    DWORD discard = 0;
    VirtualProtect(target, patch_span, old_protect, &discard);
    return true;
}

bool CheckHookTarget(const void* target, const HookDescriptor& descriptor, std::string* error) {
    MEMORY_BASIC_INFORMATION page{};
    const auto protection = [&] {
        if (!target || VirtualQuery(target, &page, sizeof(page)) != sizeof(page) ||
            page.State != MEM_COMMIT || (page.Protect & PAGE_GUARD)) {
            return DWORD{0};
        }
        return page.Protect & 0xff;
    }();
    const bool readable_code = protection == PAGE_EXECUTE_READ ||
        protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
    if (!readable_code || descriptor.expected_prologue.empty() ||
        reinterpret_cast<std::uintptr_t>(target) - reinterpret_cast<std::uintptr_t>(page.BaseAddress) +
            (std::max)(descriptor.patch_span, descriptor.expected_prologue.size()) > page.RegionSize) {
        if (error) *error = std::string("unreadable hook target for ") + ToString(descriptor.id);
        return false;
    }
    if (std::memcmp(target, descriptor.expected_prologue.data(), descriptor.expected_prologue.size()) != 0) {
        if (error) *error = std::string("prologue mismatch for ") + ToString(descriptor.id);
        return false;
    }
    return true;
}

}  // namespace

bool HookManager::Initialize(std::string* error) {
    if (initialized_) {
        return true;
    }

    registrations_.clear();
    const auto inventory = BuildHookInventorySkeleton();
    registrations_.reserve(inventory.size());
    for (const auto& descriptor : inventory) {
        HookRegistration registration{};
        registration.descriptor = descriptor;
        switch (descriptor.id) {
        case HookId::vr_world_draw:
        case HookId::vr_ui_draw:
        case HookId::vr_show_raster:
        case HookId::vr_shutdown:
        case HookId::vr_minimap_draw:
        case HookId::vr_screen_effect_draw:
        case HookId::vr_sampler_state:
        case HookId::vr_camera_task_init:
        case HookId::vr_device_release:
        case HookId::process_ui_event:
        case HookId::handle_ui_message:
        case HookId::ui_frame_manager_set_cursor:
        case HookId::simulate_key_press_and_release:
        case HookId::process_inputs:
        case HookId::update_input_device_state:
        case HookId::initialize_direct_input:
        case HookId::player_control_update:
        case HookId::main_camera_tail_follow_update:
        case HookId::flush_main_camera_tail_yaw:
        case HookId::set_camera_mode_script:
        case HookId::gi_talk:
        case HookId::cegui_renderer_constructor_2:
        case HookId::cegui_system_initialize:
        case HookId::load_font_file:
        case HookId::setup_minimap_texture:
        case HookId::combat_console_set_image_position:
        case HookId::combat_console_set_image_position_2:
        case HookId::ui_show_combat_result:
        case HookId::render_text_and_image:
        case HookId::camera_prepare:
        case HookId::camera_run_single:
        case HookId::camera_update_matrix:
        case HookId::d3d9_set_present_parameters:
        case HookId::audio_system_play_music:
        case HookId::gi_play_movie:
        case HookId::bink_player_open_video:
        case HookId::bink_player_update_and_render:
        case HookId::loose_file_overlay:
        case HookId::loose_file_exists:
        case HookId::loose_text_script_overlay:
        case HookId::combat_handle_action:
        case HookId::combat_create_stunt_action:
        case HookId::combat_execute_stunt:
        case HookId::combat_skill_damage:
        case HookId::combat_system_end:
        case HookId::crt_runtime_message:
        case HookId::crt_message_box:
        case HookId::movement_collision_check:
            registration.install_on_bootstrap = true;
            registration.descriptor.replacement = GetReplacementForHook(descriptor.id);
            if (!registration.descriptor.replacement) {
                if (error) {
                    *error = std::string("missing replacement for hook ") + ToString(descriptor.id);
                }
                return false;
            }
            break;
        default:
            registration.install_on_bootstrap = false;
            break;
        }
        registrations_.push_back(registration);
    }

    std::vector<HookDescriptor> descriptors;
    descriptors.reserve(registrations_.size());
    for (const auto& registration : registrations_) {
        descriptors.push_back(registration.descriptor);
    }
    GetRuntimeState().InitializeInventory(descriptors);
    std::stable_sort(
        registrations_.begin(),
        registrations_.end(),
        [](const HookRegistration& lhs, const HookRegistration& rhs) {
            if (lhs.install_on_bootstrap != rhs.install_on_bootstrap) {
                return lhs.install_on_bootstrap && !rhs.install_on_bootstrap;
            }
            if (lhs.descriptor.bootstrap_order != rhs.descriptor.bootstrap_order) {
                return lhs.descriptor.bootstrap_order < rhs.descriptor.bootstrap_order;
            }
            return static_cast<int>(lhs.descriptor.id) < static_cast<int>(rhs.descriptor.id);
        });
    initialized_ = true;
    return true;
}

bool HookManager::InstallBootstrapHooks(std::string* error) {
    if (!initialized_ && !Initialize(error)) {
        return false;
    }

    const auto should_install = [](const HookRegistration& registration) {
        const auto id = registration.descriptor.id;
        return registration.install_on_bootstrap &&
            (IsModSession() ? ModSessionNeedsHook(id) : (!IsVrHook(id) || VrEnabled()));
    };
    std::vector<std::string> optional_failures;
    for (auto& registration : registrations_) {
        if (!should_install(registration)) continue;
        if (!InstallHook(registration, error)) {
            const std::string base_error = error ? *error : "install failed";
            const std::string full_error =
                std::string(ToString(registration.descriptor.id)) + ": " + base_error;
            auto& state = GetRuntimeState();
            state.SetHookError(registration.descriptor.id, full_error);
            if (registration.descriptor.bootstrap_required) {
                if (error) {
                    *error = full_error;
                }
                return false;
            }

            state.AppendEventLog(
                std::string("optional_hook_install_failed hook=") +
                ToString(registration.descriptor.id) +
                " error=" + full_error);
            optional_failures.push_back(full_error);
            if (error) {
                error->clear();
            }
        }
    }
    if (!optional_failures.empty()) {
        std::string joined = "optional bootstrap hook failures: ";
        for (std::size_t i = 0; i < optional_failures.size(); ++i) {
            if (i != 0) {
                joined += " | ";
            }
            joined += optional_failures[i];
        }
        GetRuntimeState().SetLastError(joined);
    }
    return true;
}

void HookManager::UninstallAll() {
    for (auto it = registrations_.rbegin(); it != registrations_.rend(); ++it) {
        if (it->installed) {
            UninstallHook(*it);
        }
    }
}

std::vector<HookDescriptor> HookManager::CopyInventory() const {
    std::vector<HookDescriptor> descriptors;
    descriptors.reserve(registrations_.size());
    for (const auto& registration : registrations_) {
        descriptors.push_back(registration.descriptor);
    }
    return descriptors;
}

HookManager::HookRegistration* HookManager::FindRegistration(const HookId id) {
    for (auto& registration : registrations_) {
        if (registration.descriptor.id == id) {
            return &registration;
        }
    }
    return nullptr;
}

bool HookManager::InstallHook(HookRegistration& hook, std::string* error) {
    if (hook.installed) {
        return true;
    }

    auto& runtime_state = GetRuntimeState();
    const std::uintptr_t base = runtime_state.MainModuleBase();
    if (base == 0) {
        if (error) {
            *error = "main module base is not set";
        }
        return false;
    }

    hook.target = reinterpret_cast<void*>(ida::ResolveRuntimeAddress(base, hook.descriptor.ida_ea));
    if (!CheckHookTarget(hook.target, hook.descriptor, error)) {
        return false;
    }

    hook.original_bytes.resize(hook.descriptor.patch_span);
    std::memcpy(hook.original_bytes.data(), hook.target, hook.descriptor.patch_span);

    void* trampoline = VirtualAlloc(
        nullptr,
        hook.descriptor.patch_span + 5,
        MEM_COMMIT | MEM_RESERVE,
        PAGE_EXECUTE_READWRITE);
    if (!trampoline) {
        if (error) {
            *error = "VirtualAlloc trampoline failed: " + FormatWindowsError(GetLastError());
        }
        return false;
    }

    if (!CopyRelocatingX86Bytes(
            hook.target,
            trampoline,
            hook.descriptor.patch_span,
            error)) {
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    void* continue_at = static_cast<unsigned char*>(hook.target) + hook.descriptor.patch_span;
    if (!WriteJumpPatch(
            static_cast<unsigned char*>(trampoline) + hook.descriptor.patch_span,
            continue_at,
            5,
            error)) {
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }

    if (!WriteJumpPatch(
            hook.target,
            hook.descriptor.replacement,
            hook.descriptor.patch_span,
            error)) {
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }

    hook.descriptor.original_trampoline = trampoline;
    SetOriginalTrampoline(hook.descriptor.id, trampoline);
    hook.installed = true;
    runtime_state.SetHookInstalled(hook.descriptor.id, true);
    runtime_state.ClearHookError(hook.descriptor.id);
    return true;
}

void HookManager::UninstallHook(HookRegistration& hook) {
    if (!hook.installed || !hook.target || hook.original_bytes.empty()) {
        return;
    }

    DWORD old_protect = 0;
    if (!VirtualProtect(hook.target, hook.original_bytes.size(), PAGE_EXECUTE_READWRITE, &old_protect)) {
        GetRuntimeState().SetHookError(hook.descriptor.id, "could not restore original hook bytes");
        return;
    }
    std::memcpy(hook.target, hook.original_bytes.data(), hook.original_bytes.size());
    FlushInstructionCache(GetCurrentProcess(), hook.target, hook.original_bytes.size());
    DWORD discard = 0;
    VirtualProtect(hook.target, hook.original_bytes.size(), old_protect, &discard);

    if (hook.descriptor.original_trampoline) {
        VirtualFree(hook.descriptor.original_trampoline, 0, MEM_RELEASE);
        hook.descriptor.original_trampoline = nullptr;
        SetOriginalTrampoline(hook.descriptor.id, nullptr);
    }

    hook.installed = false;
    GetRuntimeState().SetHookInstalled(hook.descriptor.id, false);
}

HookManager& GetHookManager() {
    static HookManager manager;
    return manager;
}

}  // namespace pal4::inject
