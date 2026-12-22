#include "input_hooks.h"
#include <cmath>
#include "mod_overlay.h"
#include "mod_session.h"
#include "pal4mods/host.h"
#include "feature_providers.h"
#include "four_party_combat.h"
#include "vr_runtime.h"
#include "skeleton_pose.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <sstream>
#include <string>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>

#include "battle_ui_layout_hooks.h"
#include "bink_video_hooks.h"
#include "cegui_renderer_hooks.h"
#include "camera_hooks.h"
#include "combat_observation_hooks.h"
#include "cegui_bindings.h"
#include "cegui_font_hooks.h"
#include "d3d9_quality_hooks.h"
#include "dialogue_voice_lookup.h"
#include "dialogue_voice_osd.h"
#include "gamepad_runtime.h"
#include "gamepad_control_hooks.h"
#include "media_observation_hooks.h"
#include "ui_layout_runtime.h"
#include "hook_logging.h"
#include "loose_file_hooks.h"
#include "minimap_hooks.h"
#include "process_failure_hooks.h"
#include "movement_collision_observation_hooks.h"
#include "pal4inject/dialogue_voice_volume.h"
#include "pal4inject/ida_addresses.h"
#include "pal4inject/input_logic.h"
#include "pal4inject/input_queue.h"
#include "runtime_state.h"
#include "runtime_preferences.h"

namespace pal4::inject {
namespace {

using ProcessUiEventFn = bool (__thiscall*)(void*, HWND, UINT, WPARAM, LPARAM);
using HandleUiMessageAndProcessFn = char (__thiscall*)(void*, HWND, UINT, WPARAM, LPARAM);
using SimulateKeyPressAndReleaseFn = bool (__thiscall*)(void*, WPARAM);
using ProcessInputsFn = int (__cdecl*)();
using GetInputManagerFn = void* (__cdecl*)();
using UpdateInputDeviceStateFn = int (__thiscall*)(void*);
using InputManagerGetKeyStateFn = SHORT (__thiscall*)(void*, int);
using UpdateKeyTimingInfoFn = int (__thiscall*)(void*, int, int, int);
using InitializeDirectInputFn = int (__thiscall*)(void*, HINSTANCE, int, int);
using UiFrameManagerSetCursorFn = char (__thiscall*)(void*, const char*);
using GiTalkFn = char (__cdecl*)(void*, void*);
using DialogueTextShowFn = void* (__thiscall*)(void*, void*, float);
using MapVirtualKeyToUiKeyFn = int (__thiscall*)(void*, unsigned int);
using EnableMouseCaptureFn = void (__thiscall*)(unsigned char*);
using DisableMouseCaptureFn = void (__thiscall*)(unsigned char*);
using UiFrameManagerGetInstanceFn = void* (__cdecl*)();
using PalGameIvGetInstanceFn = void* (__cdecl*)();

using RendererQueryDisplaySizeFn = void (__thiscall*)(void*, void*);
using RendererFireEventFn = void (__thiscall*)(void*, const void*, void*, const void*);

struct EventArgsMirror {
    const void* vftable = nullptr;
    unsigned char handled = 0;
    unsigned char padding[3]{};
};

enum class ProcessUiDispatchPath : std::uint8_t {
    replacement = 0,
    fallback_original,
    rejected,
};

struct ProcessUiDispatchResult {
    bool handled = false;
    ProcessUiDispatchPath path = ProcessUiDispatchPath::replacement;
    std::string error;
};

ProcessUiEventFn g_original_process_ui_event = nullptr;
HandleUiMessageAndProcessFn g_original_handle_ui_message = nullptr;
SimulateKeyPressAndReleaseFn g_original_simulate_key_press_and_release = nullptr;
ProcessInputsFn g_original_process_inputs = nullptr;
UpdateInputDeviceStateFn g_original_update_input_device_state = nullptr;
InitializeDirectInputFn g_original_initialize_direct_input = nullptr;
UiFrameManagerSetCursorFn g_original_ui_frame_manager_set_cursor = nullptr;
GiTalkFn g_original_gi_talk = nullptr;
DialogueTextShowFn g_original_dialogue_text_show = nullptr;
std::atomic<DWORD> g_process_inputs_thread_id{0};
SynchronousUiMessageQueue g_main_thread_ui_queue;
constexpr std::uint32_t kMainThreadUiDispatchTimeoutMs = 5000;
constexpr int kInputManagerKeyCount = 163;

constexpr unsigned char kInjectedTalkTextGbk[] = {
    0xD2, 0xD1, 0xD7, 0xA2, 0xC8, 0xEB, 0x00,
};

struct GiTalkStringArg {
    std::uint32_t reserved = 0;
    const char* text = nullptr;
};

GiTalkStringArg g_injected_gi_talk_arg = {
    0,
    reinterpret_cast<const char*>(kInjectedTalkTextGbk),
};

std::string ReadGiTalkStringArg(void* argument) {
    if (!argument) {
        return {};
    }
    GiTalkStringArg value{};
    SIZE_T bytes_read = 0;
    if (!ReadProcessMemory(
            GetCurrentProcess(),
            argument,
            &value,
            sizeof(value),
            &bytes_read) ||
        bytes_read != sizeof(value) || !value.text) {
        return {};
    }
    std::string text;
    text.reserve(32);
    for (std::size_t index = 0; index < 255; ++index) {
        char character = 0;
        bytes_read = 0;
        if (!ReadProcessMemory(
                GetCurrentProcess(),
                value.text + index,
                &character,
                1,
                &bytes_read) ||
            bytes_read != 1 || character == '\0') {
            break;
        }
        const unsigned char byte = static_cast<unsigned char>(character);
        text.push_back(byte >= 0x20U && byte <= 0x7EU ? character : '?');
    }
    return text;
}

std::string ReadGiTalkStringRawBytes(void* argument) {
    if (!argument) {
        return {};
    }
    GiTalkStringArg value{};
    SIZE_T bytes_read = 0;
    if (!ReadProcessMemory(
            GetCurrentProcess(),
            argument,
            &value,
            sizeof(value),
            &bytes_read) ||
        bytes_read != sizeof(value) || !value.text) {
        return {};
    }
    std::string text;
    text.reserve(32);
    for (std::size_t index = 0; index < 255; ++index) {
        char character = 0;
        bytes_read = 0;
        if (!ReadProcessMemory(
                GetCurrentProcess(),
                value.text + index,
                &character,
                1,
                &bytes_read) ||
            bytes_read != 1 || character == '\0') {
            break;
        }
        text.push_back(character);
    }
    return text;
}

// A native voice key is only usable when it is a single plain resource number.
// Reconstructed scripts contain multi-value keys like "44681; 45692" which never
// resolve to a file, so those lines fall through to the lookup table.
bool IsUsableNativeVoiceKey(const std::string& voice_key) {
    if (voice_key.size() < 4 || voice_key.size() > 6) return false;
    for (const char ch : voice_key) {
        if (ch < '0' || ch > '9') return false;
    }
    return true;
}

char g_lookup_voice_id[16] = {0};

// The script VM passes more than a {tag, pointer} pair; keep the full original
// field block and only replace the text pointer plus a trailing length field.
struct LookupVoiceArgument {
    std::uint32_t reserved = 0;
    const char* text = nullptr;
    std::uint32_t length = 0;
    std::uint32_t extra[5] = {0, 0, 0, 0, 0};
};

LookupVoiceArgument g_lookup_voice_arg{};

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

BOOL CALLBACK FindCurrentProcessWindowProc(HWND hwnd, LPARAM lparam) {
    if (!IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) != nullptr) {
        return TRUE;
    }

    DWORD process_id = 0;
    GetWindowThreadProcessId(hwnd, &process_id);
    if (process_id != GetCurrentProcessId()) {
        return TRUE;
    }

    auto* out = reinterpret_cast<HWND*>(lparam);
    if (out) {
        *out = hwnd;
    }
    return FALSE;
}

HWND FindCurrentProcessWindow() {
    HWND hwnd = nullptr;
    EnumWindows(&FindCurrentProcessWindowProc, reinterpret_cast<LPARAM>(&hwnd));
    return hwnd;
}

std::string FormatPointer(const void* value) {
    std::ostringstream out;
    out << "0x" << std::hex << std::uppercase << reinterpret_cast<std::uintptr_t>(value);
    return out.str();
}

std::uintptr_t MainModuleBase() {
    auto& state = GetRuntimeState();
    std::uintptr_t base = state.MainModuleBase();
    if (base == 0) {
        base = reinterpret_cast<std::uintptr_t>(GetModuleHandleA(nullptr));
        state.SetMainModuleBase(base);
    }
    return base;
}

template <typename Fn>
Fn ResolveRuntimeFunction(const std::uint32_t ida_ea) {
    const auto base = MainModuleBase();
    if (base == 0) {
        return nullptr;
    }
    return reinterpret_cast<Fn>(ida::ResolveRuntimeAddress(base, ida_ea));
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

void LogHookEvent(const HookId id, const std::string_view text) {
    AppendHookEventLog(id, text);
}

ProcessUiDispatchResult CallOriginalProcessUiEvent(
    void* self,
    const HWND hwnd,
    const UINT msg,
    const WPARAM wparam,
    const LPARAM lparam) {
    ProcessUiDispatchResult result{};
    result.path = ProcessUiDispatchPath::fallback_original;
    result.handled = g_original_process_ui_event
        ? g_original_process_ui_event(self, hwnd, msg, wparam, lparam)
        : false;
    if (!g_original_process_ui_event) {
        result.error = "original ProcessUIEvent trampoline is null";
        result.path = ProcessUiDispatchPath::rejected;
    }
    return result;
}

ProcessUiDispatchResult FallbackOrRejectProcessUiEvent(
    const HookMode mode,
    void* self,
    const HWND hwnd,
    const UINT msg,
    const WPARAM wparam,
    const LPARAM lparam,
    const std::string_view reason) {
    auto& state = GetRuntimeState();
    state.SetHookError(HookId::process_ui_event, reason);
    state.SetLastError(reason);
    if (mode == HookMode::replace_with_fallback) {
        auto fallback = CallOriginalProcessUiEvent(self, hwnd, msg, wparam, lparam);
        if (fallback.error.empty()) {
            fallback.error = reason;
        }
        return fallback;
    }

    ProcessUiDispatchResult rejected{};
    rejected.handled = false;
    rejected.path = ProcessUiDispatchPath::rejected;
    rejected.error = std::string(reason);
    return rejected;
}

bool FireRendererDisplaySizeChanged(
    const CeguiBindings& bindings,
    void* system,
    std::string* error) {
    if (!system) {
        if (error) {
            *error = "system pointer is null";
        }
        return false;
    }

    auto* renderer = *reinterpret_cast<void**>(static_cast<unsigned char*>(system) + 0x1C);
    if (!renderer) {
        return true;
    }
    if (!bindings.event_args_vftable ||
        !bindings.renderer_event_namespace ||
        !bindings.renderer_event_display_size_changed) {
        if (error) {
            *error = "renderer event constants are unavailable";
        }
        return false;
    }

    auto** vtable = *reinterpret_cast<void***>(renderer);
    if (!vtable) {
        if (error) {
            *error = "renderer vtable is null";
        }
        return false;
    }

    const auto query_display_size = reinterpret_cast<RendererQueryDisplaySizeFn>(vtable[18]);
    const auto fire_event = reinterpret_cast<RendererFireEventFn>(vtable[5]);
    if (!query_display_size || !fire_event) {
        if (error) {
            *error = "renderer event slots are unavailable";
        }
        return false;
    }

    std::uint64_t renderer_metrics_storage = 0;
    query_display_size(renderer, &renderer_metrics_storage);

    EventArgsMirror args{};
    args.vftable = bindings.event_args_vftable;
    args.handled = 0;
    fire_event(
        renderer,
        bindings.renderer_event_display_size_changed,
        &args,
        bindings.renderer_event_namespace);
    return true;
}

bool RequestGuiSheetRedraw(
    const CeguiBindings& bindings,
    void* system,
    std::string* error) {
    if (!system) {
        if (error) {
            *error = "system pointer is null";
        }
        return false;
    }
    if (!bindings.request_redraw) {
        if (error) {
            *error = "requestRedraw binding is unavailable";
        }
        return false;
    }

    void* gui_sheet = *reinterpret_cast<void**>(static_cast<unsigned char*>(system) + 0x30);
    if (!gui_sheet) {
        return true;
    }
    bindings.request_redraw(gui_sheet);
    return true;
}

ProcessUiDispatchResult DispatchInjectedUiPlan(
    const UiInjectedPlan& plan,
    void* self,
    const HWND hwnd,
    const UINT msg,
    const WPARAM wparam,
    const LPARAM lparam,
    const HookMode mode) {
    CeguiBindings bindings{};
    std::string error;
    if (!TryGetCeguiBindings(&bindings, &error)) {
        return FallbackOrRejectProcessUiEvent(
            mode,
            self,
            hwnd,
            msg,
            wparam,
            lparam,
            error);
    }

    void* system = bindings.get_system_singleton_ptr
        ? bindings.get_system_singleton_ptr()
        : nullptr;
    if (!system) {
        return FallbackOrRejectProcessUiEvent(
            mode,
            self,
            hwnd,
            msg,
            wparam,
            lparam,
            "CEGUI system singleton is null");
    }

    ProcessUiDispatchResult result{};
    result.path = ProcessUiDispatchPath::replacement;
    switch (plan.action) {
    case UiInjectedAction::return_false:
        result.handled = false;
        return result;
    case UiInjectedAction::key_down:
        result.handled = bindings.inject_key_down
            ? bindings.inject_key_down(system, plan.code)
            : false;
        return result;
    case UiInjectedAction::key_up:
        result.handled = bindings.inject_key_up
            ? bindings.inject_key_up(system, plan.code)
            : false;
        return result;
    case UiInjectedAction::char_input:
        result.handled = bindings.inject_char
            ? bindings.inject_char(system, plan.code)
            : false;
        return result;
    case UiInjectedAction::mouse_button_down:
        result.handled = bindings.inject_mouse_button_down
            ? bindings.inject_mouse_button_down(system, plan.code)
            : false;
        return result;
    case UiInjectedAction::mouse_button_up:
        result.handled = bindings.inject_mouse_button_up
            ? bindings.inject_mouse_button_up(system, plan.code)
            : false;
        return result;
    case UiInjectedAction::mouse_wheel:
        result.handled = bindings.inject_mouse_wheel_change
            ? bindings.inject_mouse_wheel_change(system, plan.wheel_delta)
            : false;
        return result;
    case UiInjectedAction::disable_mouse_capture: {
        const auto disable_mouse_capture = ResolveRuntimeFunction<DisableMouseCaptureFn>(
            ida::kDisableMouseCapture);
        if (!disable_mouse_capture) {
            return FallbackOrRejectProcessUiEvent(
                mode,
                self,
                hwnd,
                msg,
                wparam,
                lparam,
                "DisableMouseCapture resolver failed");
        }
        disable_mouse_capture(static_cast<unsigned char*>(self));
        result.handled = false;
        return result;
    }
    case UiInjectedAction::mouse_move: {
        const auto* const provider = WidescreenProvider();
        const auto* const config = provider ? ReadGameConfigPointer() : nullptr;
        const auto renderer_mode = GetRuntimeState().GetHookMode(HookId::cegui_renderer_constructor_2);
        float x = 0.0F;
        float y = 0.0F;
        if (!config || renderer_mode == HookMode::observe_only || renderer_mode == HookMode::mirror_compare ||
            !provider->mouse_position(config[0], config[1], static_cast<float>(LOWORD(lparam)),
                                      static_cast<float>(HIWORD(lparam)), &x, &y)) {
            return CallOriginalProcessUiEvent(self, hwnd, msg, wparam, lparam);
        }
        const auto enable_mouse_capture = ResolveRuntimeFunction<EnableMouseCaptureFn>(
            ida::kEnableMouseCapture);
        if (!enable_mouse_capture || !bindings.inject_mouse_position) {
            return FallbackOrRejectProcessUiEvent(
                mode,
                self,
                hwnd,
                msg,
                wparam,
                lparam,
                "mouse-move dependencies are unavailable");
        }

        enable_mouse_capture(static_cast<unsigned char*>(self));
        result.handled = bindings.inject_mouse_position(system, x, y);
        return result;
    }
    case UiInjectedAction::renderer_size_changed:
    case UiInjectedAction::renderer_size_changed_and_redraw: {
        if (!FireRendererDisplaySizeChanged(bindings, system, &error)) {
            return FallbackOrRejectProcessUiEvent(
                mode,
                self,
                hwnd,
                msg,
                wparam,
                lparam,
                error);
        }
        if (plan.action == UiInjectedAction::renderer_size_changed_and_redraw &&
            !RequestGuiSheetRedraw(bindings, system, &error)) {
            return FallbackOrRejectProcessUiEvent(
                mode,
                self,
                hwnd,
                msg,
                wparam,
                lparam,
                error);
        }
        result.handled = false;
        return result;
    }
    case UiInjectedAction::fallback_to_original:
        break;
    }

    return FallbackOrRejectProcessUiEvent(
        mode,
        self,
        hwnd,
        msg,
        wparam,
        lparam,
        "unhandled injected UI plan");
}

ProcessUiDispatchResult DispatchProcessUiEventShared(
    void* self,
    const HWND hwnd,
    const UINT msg,
    const WPARAM wparam,
    const LPARAM lparam) {
    auto& state = GetRuntimeState();
    const HookMode mode = state.GetHookMode(HookId::process_ui_event);
    if (mode == HookMode::observe_only) {
        return CallOriginalProcessUiEvent(self, hwnd, msg, wparam, lparam);
    }
    if (mode == HookMode::mirror_compare) {
        state.SetHookError(
            HookId::process_ui_event,
            "mirror_compare currently falls back to the original path to avoid double side effects");
        return CallOriginalProcessUiEvent(self, hwnd, msg, wparam, lparam);
    }

    std::uint32_t mapped_key = 0;
    if (msg == WM_KEYDOWN || msg == WM_KEYUP) {
        const auto map_virtual_key = ResolveRuntimeFunction<MapVirtualKeyToUiKeyFn>(
            ida::kMapVirtualKeyToUiKey);
        if (!map_virtual_key) {
            return FallbackOrRejectProcessUiEvent(
                mode,
                self,
                hwnd,
                msg,
                wparam,
                lparam,
                "MapVirtualKeyToUiKey resolver failed");
        }
        mapped_key = static_cast<std::uint32_t>(
            map_virtual_key(self, static_cast<unsigned int>(wparam)));
    }

    const auto plan = BuildUiInjectedPlan(msg, mapped_key, static_cast<std::uint32_t>(wparam));
    if (plan.action == UiInjectedAction::fallback_to_original) {
        return FallbackOrRejectProcessUiEvent(
            mode,
            self,
            hwnd,
            msg,
            wparam,
            lparam,
            "message is not handled by the injected Phase 2 ProcessUIEvent path");
    }
    return DispatchInjectedUiPlan(plan, self, hwnd, msg, wparam, lparam, mode);
}

void LogProcessUiDispatch(
    const HookId hook_id,
    const UINT msg,
    const HookMode mode,
    const ProcessUiDispatchResult& result) {
    std::ostringstream out;
    out
        << "hook=" << ToString(hook_id)
        << " msg=" << DescribeWindowsMessage(msg)
        << " mode=" << ToString(mode)
        << " path=";
    switch (result.path) {
    case ProcessUiDispatchPath::replacement:
        out << "replacement";
        break;
    case ProcessUiDispatchPath::fallback_original:
        out << "fallback_original";
        break;
    case ProcessUiDispatchPath::rejected:
        out << "rejected";
        break;
    }
    out << " result=" << (result.handled ? 1 : 0);
    if (!result.error.empty()) {
        out << " error=" << result.error;
    }
    LogHookEvent(hook_id, out.str());
}

bool SimulateKeyPressMirror(
    void* process_context,
    const WPARAM key,
    std::string* error) {
    if (!process_context) {
        if (error) {
            *error = "ProcessUIEvent context is null";
        }
        return false;
    }

    const auto key_down = DispatchProcessUiEventShared(process_context, nullptr, WM_KEYDOWN, key, 0);
    const auto key_up = DispatchProcessUiEventShared(process_context, nullptr, WM_KEYUP, key, 0);
    if (!key_down.error.empty()) {
        if (error) {
            *error = key_down.error;
        }
    }
    if (!key_up.error.empty()) {
        if (error) {
            *error = key_up.error;
        }
    }

    std::ostringstream out;
    out
        << "hook=simulate_key_press_mirror key=" << key
        << " keydown=" << (key_down.handled ? 1 : 0)
        << " keyup=" << (key_up.handled ? 1 : 0);
    if (!key_up.error.empty()) {
        out << " error=" << key_up.error;
    }
    LogHookEvent(HookId::simulate_key_press_and_release, out.str());
    return key_up.handled;
}

bool DispatchUiMessageOnGameThread(
    const UiMessageCommand& command,
    std::string* error,
    bool* out_message_handled) {
    if (out_message_handled) {
        *out_message_handled = false;
    }
    const auto get_ui_frame_manager = ResolveRuntimeFunction<UiFrameManagerGetInstanceFn>(
        ida::kUiFrameManagerGetInstance);
    const auto handle_ui_message = ResolveRuntimeFunction<HandleUiMessageAndProcessFn>(
        ida::kHandleUiMessageAndProcess);
    if (!get_ui_frame_manager || !handle_ui_message) {
        if (error) {
            *error = "UI dispatch helpers are unavailable";
        }
        return false;
    }

    void* ui_frame_manager = get_ui_frame_manager();
    if (!ui_frame_manager) {
        if (error) {
            *error = "UIFrameManager_GetInstance returned null";
        }
        return false;
    }

    const char handled = handle_ui_message(
        ui_frame_manager,
        nullptr,
        static_cast<UINT>(command.msg),
        static_cast<WPARAM>(command.wparam),
        static_cast<LPARAM>(command.lparam));
    if (out_message_handled) {
        *out_message_handled = handled != 0;
    }
    if (error) {
        error->clear();
    }
    ReadCurrentPalivEntry();
    GetRuntimeState().SetLastUiEvent(std::string("dispatch:") + DescribeWindowsMessage(command.msg));
    LogHookEvent(
        HookId::handle_ui_message,
        std::string("dispatch_ui_message path=main_thread_seam msg=") +
        DescribeWindowsMessage(command.msg) +
        " handled=" + std::to_string(handled != 0));
    return true;
}

void DrainMainThreadUiQueue() {
    SynchronousUiMessageQueue::Ticket ticket;
    while (g_main_thread_ui_queue.TryPop(&ticket)) {
        if (g_main_thread_ui_queue.IsCanceled(ticket)) {
            continue;
        }
        bool message_handled = false;
        std::string error;
        const bool delivered = DispatchUiMessageOnGameThread(
            ticket->command,
            &error,
            &message_handled);
        g_main_thread_ui_queue.Complete(
            ticket,
            delivered,
            message_handled,
            std::move(error));
    }
}

void LogLowLevelObserveOnlyHook(
    const HookId hook_id,
    const void* self,
    const std::string_view extra = {}) {
    std::ostringstream out;
    out
        << "hook=" << ToString(hook_id)
        << " mode=observe_only"
        << " tick=" << GetTickCount()
        << " this=" << FormatPointer(self);
    if (!extra.empty()) {
        out << ' ' << extra;
    }
    LogHookEvent(hook_id, out.str());
}

bool HandleGiTalkVolumeHotkeyMessage(
    const UINT message,
    const WPARAM wparam,
    const LPARAM lparam) {
    constexpr LPARAM kPreviousKeyStateMask = static_cast<LPARAM>(1) << 30;
    const bool auto_repeat =
        (message == WM_KEYDOWN || message == WM_SYSKEYDOWN) &&
        (lparam & kPreviousKeyStateMask) != 0;
    const auto* provider = DialogueVolumeProvider();
    int32_t direction = 0;
    if (!provider || !provider->key_step(message, static_cast<std::uint32_t>(wparam), auto_repeat, &direction)) {
        return false;
    }
    if (direction == 0) return true;

    auto& state = GetRuntimeState();
    const float previous = state.GetGiTalkVolume();
    const float requested = provider->step_gain(previous, direction);
    if (requested != previous) {
        if (!IsModSession()) {
            ApplyGiTalkVolumePreference(requested, true, true);
        } else {
            std::string error;
            if (!SaveModSetting("pal4plus.dialogue_volume", "volume",
                                std::to_string(std::lround(requested * 100.0F)), error)) {
                state.SetLastError(error);
                return true;
            }
        }
    }
    ShowGiTalkVolumeOsd(requested);

    std::string active_voice_error;
    const bool active_voice_applied =
        RefreshActiveGiTalkVoiceVolume(&active_voice_error);
    std::ostringstream log;
    log << "feature=gi_talk_volume event=hotkey"
        << " key=" << (direction < 0 ? "[" : "]")
        << " previous=" << previous
        << " current=" << requested
        << " active_voice_applied=" << (active_voice_applied ? 1 : 0);
    if (!active_voice_error.empty()) {
        log << " active_voice_status=" << active_voice_error;
    }
    AppendCriticalHookEventLog(log.str());
    return true;
}

void ObserveMouseMoveActivity(const HWND hwnd, const LPARAM lparam) {
    RECT client{};
    const int x = static_cast<short>(LOWORD(lparam));
    const int y = static_cast<short>(HIWORD(lparam));
    if (hwnd && GetClientRect(hwnd, &client) &&
        IsCapturedMouseRecenterPosition(
            x,
            y,
            client.right - client.left,
            client.bottom - client.top)) {
        return;
    }
    NotifyMouseInputActivity();
}

}  // namespace

bool __fastcall Hook_ProcessUiEvent(
    void* self,
    void*,
    const HWND hwnd,
    const UINT msg,
    const WPARAM wparam,
    const LPARAM lparam) {
    auto& state = GetRuntimeState();
    state.IncrementHookCall(HookId::process_ui_event);
    state.SetUiDispatchReady(true);
    if (msg == WM_MOUSEMOVE) {
        ObserveMouseMoveActivity(hwnd, lparam);
    } else if (msg == WM_SETCURSOR && LOWORD(lparam) == HTCLIENT) {
        RefreshGamepadCursorForClient();
    }
    if ((!IsModSession() || ModFeatureEnabled("four_party")) &&
        HandleFourPartyInputMessage(msg, wparam, lparam)) {
        ReadCurrentPalivEntry();
        return true;
    }
    if (HandleVrHotkey(msg, wparam, lparam) ||
        ((!IsModSession() || ModFeatureEnabled("dialogue_volume")) &&
         HandleGiTalkVolumeHotkeyMessage(msg, wparam, lparam))) {
        ReadCurrentPalivEntry();
        return true;
    }
    state.SetLastUiEvent(DescribeWindowsMessage(msg));
    const auto result = DispatchProcessUiEventShared(self, hwnd, msg, wparam, lparam);
    ReadCurrentPalivEntry();
    LogProcessUiDispatch(HookId::process_ui_event, msg, state.GetHookMode(HookId::process_ui_event), result);
    return result.handled;
}

char __fastcall Hook_HandleUiMessageAndProcess(
    void* self,
    void*,
    const HWND hwnd,
    const UINT msg,
    const WPARAM wparam,
    const LPARAM lparam) {
    auto& state = GetRuntimeState();
    state.IncrementHookCall(HookId::handle_ui_message);
    state.SetUiDispatchReady(true);
    const bool key = msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP;
    const auto code = static_cast<std::int32_t>(wparam);
    const auto down = (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) ? 1 : 0;
    if (IsModSession() && (HandleModOverlayMessage(hwnd, msg, wparam, lparam) ||
        (key && DispatchModEvent(PAL4_MOD_EVENT_KEY, PAL4_MOD_BEFORE, code, down)))) {
        return 1;
    }
    struct KeyAfter {
        bool key;
        std::int32_t code, down;
        ~KeyAfter() { if (key) DispatchModEvent(PAL4_MOD_EVENT_KEY, PAL4_MOD_AFTER, code, down); }
    } notify{key && IsModSession(), code, down};
    if (msg == WM_MOUSEMOVE) {
        ObserveMouseMoveActivity(hwnd, lparam);
    } else if (msg == WM_SETCURSOR && LOWORD(lparam) == HTCLIENT) {
        // PAL4_Main_WndProc picks the scene cursor before calling this seam.
        RefreshGamepadCursorForClient();
    }
    if (((!IsModSession() || ModFeatureEnabled("four_party")) &&
         HandleFourPartyInputMessage(msg, wparam, lparam)) ||
        HandleVrHotkey(msg, wparam, lparam) ||
        ((!IsModSession() || ModFeatureEnabled("dialogue_volume")) &&
         HandleGiTalkVolumeHotkeyMessage(msg, wparam, lparam))) {
        ReadCurrentPalivEntry();
        return 1;
    }
    state.SetLastUiEvent(std::string("HandleUIMessageAndProcess:") + DescribeWindowsMessage(msg));

    const HookMode handle_mode = state.GetHookMode(HookId::handle_ui_message);
    if (handle_mode == HookMode::observe_only || handle_mode == HookMode::mirror_compare) {
        LogHookEvent(
            HookId::handle_ui_message,
            std::string("hook=handle_ui_message mode=") + ToString(handle_mode) +
            " path=fallback_original msg=" + DescribeWindowsMessage(msg));
        return g_original_handle_ui_message
            ? g_original_handle_ui_message(self, hwnd, msg, wparam, lparam)
            : 0;
    }

    auto* raw_self = static_cast<unsigned char*>(self);
    auto* message_handled = raw_self + ida::kUiFrameManagerMessageHandledByteOffset;
    auto* escape_simulation = raw_self + ida::kUiFrameManagerEscapeSimulationByteOffset;
    auto* process_context = *reinterpret_cast<void**>(
        raw_self + ida::kUiFrameManagerProcessUiEventThisOffset);

    *message_handled = 0;
    ProcessUiDispatchResult result{};
    if (process_context) {
        result = DispatchProcessUiEventShared(process_context, hwnd, msg, wparam, lparam);
        *message_handled = result.handled ? 1 : 0;
    }

    if (msg == WM_RBUTTONUP && process_context && *escape_simulation) {
        std::string esc_error;
        const bool esc_result = SimulateKeyPressMirror(process_context, VK_ESCAPE, &esc_error);
        std::ostringstream esc_log;
        esc_log
            << "hook=handle_ui_message esc_simulation=inline_mirror"
            << " result=" << (esc_result ? 1 : 0);
        if (!esc_error.empty()) {
            esc_log << " error=" << esc_error;
            state.SetLastError(esc_error);
        }
        LogHookEvent(HookId::handle_ui_message, esc_log.str());
    }

    ReadCurrentPalivEntry();
    std::ostringstream log_line;
    log_line
        << "hook=handle_ui_message mode=" << ToString(handle_mode)
        << " msg=" << DescribeWindowsMessage(msg)
        << " handled_byte=" << static_cast<int>(*message_handled)
        << " context=" << FormatPointer(process_context);
    if (!result.error.empty()) {
        log_line << " error=" << result.error;
    }
    LogHookEvent(HookId::handle_ui_message, log_line.str());
    return *message_handled;
}

char __fastcall Hook_UiFrameManagerSetCursor(
    void* self,
    void*,
    const char* cursor_name) {
    auto& state = GetRuntimeState();
    state.IncrementHookCall(HookId::ui_frame_manager_set_cursor);
    const auto mode = state.GetHookMode(HookId::ui_frame_manager_set_cursor);
    if ((mode == HookMode::replace_with_fallback ||
         mode == HookMode::replace_strict) &&
        ShouldSuppressNativeCursor()) {
        // Suppress PAL4's native cursor while the gamepad owns input or CEGUI
        // is already drawing its own UI cursor. This prevents two pointers.
        SetCursor(nullptr);
        return 0;
    }
    return g_original_ui_frame_manager_set_cursor
        ? g_original_ui_frame_manager_set_cursor(self, cursor_name)
        : 0;
}

bool __fastcall Hook_SimulateKeyPressAndRelease(
    void* self,
    void*,
    const WPARAM wide_char) {
    auto& state = GetRuntimeState();
    state.IncrementHookCall(HookId::simulate_key_press_and_release);
    const HookMode mode = state.GetHookMode(HookId::simulate_key_press_and_release);
    if (mode == HookMode::observe_only || mode == HookMode::mirror_compare) {
        LogHookEvent(
            HookId::simulate_key_press_and_release,
            std::string("hook=simulate_key_press_and_release mode=") + ToString(mode) +
            " path=fallback_original key=" + std::to_string(wide_char));
        return g_original_simulate_key_press_and_release
            ? g_original_simulate_key_press_and_release(self, wide_char)
            : false;
    }

    auto* process_context = reinterpret_cast<void**>(self)[102];
    std::string error;
    const bool result = SimulateKeyPressMirror(process_context, wide_char, &error);
    if (!error.empty()) {
        state.SetLastError(error);
    }
    ReadCurrentPalivEntry();
    return result;
}

int __cdecl Hook_ProcessInputs() {
    g_process_inputs_thread_id.store(GetCurrentThreadId(), std::memory_order_release);
    auto& state = GetRuntimeState();
    state.IncrementHookCall(HookId::process_inputs);
    DrainMainThreadUiQueue();
    DispatchModEvent(PAL4_MOD_EVENT_FRAME, PAL4_MOD_BEFORE);
    struct FrameAfter {
        ~FrameAfter() { DispatchModEvent(PAL4_MOD_EVENT_FRAME, PAL4_MOD_AFTER); }
    } notify;
    DispatchGameUiLayout();
    LogLowLevelObserveOnlyHook(HookId::process_inputs, nullptr);
    const auto mode = state.GetHookMode(HookId::process_inputs);
    if (!state.GamepadEnabled() || mode == HookMode::observe_only ||
        mode == HookMode::mirror_compare) {
        return g_original_process_inputs
            ? g_original_process_inputs()
            : 0;
    }

    const auto get_input_manager =
        ResolveRuntimeFunction<GetInputManagerFn>(ida::kGetInputManager);
    const auto update_input_device_state =
        ResolveRuntimeFunction<UpdateInputDeviceStateFn>(ida::kUpdateInputDeviceState);
    const auto get_key_state =
        ResolveRuntimeFunction<InputManagerGetKeyStateFn>(ida::kInputManagerGetKeyState);
    const auto update_key_timing_info =
        ResolveRuntimeFunction<UpdateKeyTimingInfoFn>(ida::kUpdateKeyTimingInfo);
    const auto* const key_code_table =
        static_cast<const std::uint16_t*>(ResolveRuntimeData(ida::kKeyCodeTable));
    if (!get_input_manager || !update_input_device_state || !get_key_state ||
        !update_key_timing_info || !key_code_table) {
        state.SetLastError("gamepad ProcessInputs helpers are unavailable");
        return g_original_process_inputs
            ? g_original_process_inputs()
            : 0;
    }

    void* const input_manager = get_input_manager();
    if (!input_manager) {
        state.SetLastError("gamepad GetInputManager returned null in ProcessInputs");
        return g_original_process_inputs
            ? g_original_process_inputs()
            : 0;
    }

    update_input_device_state(input_manager);
    ReadCurrentPalivEntry();
    TickGamepadInput(!IsModSession() || !ModOverlayCapturesInput());

    int result = 0;
    for (int index = 0; index < kInputManagerKeyCount; ++index) {
        const int key_code = static_cast<int>(key_code_table[index]);
        const SHORT key_state = get_key_state(input_manager, key_code);
        const int pressed = (key_state == 1 || key_state == 3) ? 1 : 0;
        result = update_key_timing_info(
            input_manager,
            static_cast<int>(timeGetTime()),
            index,
            pressed);
    }
    return result;
}

int __fastcall Hook_UpdateInputDeviceState(void* self, void*) {
    GetRuntimeState().IncrementHookCall(HookId::update_input_device_state);
    LogLowLevelObserveOnlyHook(HookId::update_input_device_state, self);
    return g_original_update_input_device_state
        ? g_original_update_input_device_state(self)
        : 0;
}

int __fastcall Hook_InitializeDirectInput(
    void* self,
    void*,
    const HINSTANCE hinst,
    const int arg3,
    const int arg4) {
    GetRuntimeState().IncrementHookCall(HookId::initialize_direct_input);
    std::ostringstream extra;
    extra
        << "hinst=" << FormatPointer(hinst)
        << " arg3=" << arg3
        << " arg4=" << arg4;
    LogLowLevelObserveOnlyHook(HookId::initialize_direct_input, self, extra.str());
    return g_original_initialize_direct_input
        ? g_original_initialize_direct_input(self, hinst, arg3, arg4)
        : 0;
}

char CallOriginalGiTalk(void* const text_arg, void* const voice_key_arg) {
    if (!g_original_gi_talk) {
        return 0;
    }
    ScopedGiTalkVoiceRequest voice_request;
    return g_original_gi_talk(text_arg, voice_key_arg);
}

// Dialogue-box text setter reached by giTalk (0x5DFB10) and giRandTalk (0x5DFEE0).
// giTalk handles its own voice from its voice-key argument; giRandTalk shows random
// town NPC lines without ever calling giTalk, so resolve the voice table here.
void* __fastcall Hook_DialogueTextShow(
    void* const self,
    void* const,
    void* const text_arg,
    const float delay) {
    auto& state = GetRuntimeState();
    state.IncrementHookCall(HookId::dialogue_text_show);
    if (text_arg && !IsGiTalkVoiceRequestActive()) {
        const auto raw_text = ReadGiTalkStringRawBytes(text_arg);
        if (!raw_text.empty()) {
            const auto lookup = ObserveDialogueLineFromDialogShow(raw_text, false);
            if (lookup.kind == DialogueVoiceDecision::Kind::kPlay &&
                !lookup.voice_id.empty()) {
                PlayDialogueVoiceSample(lookup.voice_id);
            }
        }
    }
    if (!g_original_dialogue_text_show) {
        state.SetHookError(HookId::dialogue_text_show,
                           "original dialogue text show trampoline is null");
        return nullptr;
    }
    return g_original_dialogue_text_show(self, text_arg, delay);
}

char __cdecl Hook_GiTalk(void* text_arg, void* voice_key_arg) {
    auto& state = GetRuntimeState();
    state.IncrementHookCall(HookId::gi_talk);
    state.SetLastUiEvent("giTalk");

    const auto voice_key = ReadGiTalkStringArg(voice_key_arg);
    const bool native_voice_ok = IsUsableNativeVoiceKey(voice_key);
    const auto raw_text = ReadGiTalkStringRawBytes(text_arg);
    const auto lookup = ObserveDialogueLine(raw_text, native_voice_ok);
    std::ostringstream observed;
    observed << "hook=gi_talk media=voice event=requested"
             << " voice_key=" << (voice_key.empty() ? "unknown" : voice_key)
             << " text_arg=" << FormatPointer(text_arg);
    LogHookEvent(HookId::gi_talk, observed.str());

    void* effective_voice_arg = voice_key_arg;
    if (!native_voice_ok && lookup.kind == DialogueVoiceDecision::Kind::kPlay &&
        !lookup.voice_id.empty() && lookup.voice_id.size() < sizeof(g_lookup_voice_id)) {
        std::memcpy(g_lookup_voice_id, lookup.voice_id.c_str(), lookup.voice_id.size() + 1);
        g_lookup_voice_arg = LookupVoiceArgument{};
        SIZE_T voice_bytes = 0;
        if (voice_key_arg) {
            ReadProcessMemory(GetCurrentProcess(), voice_key_arg, &g_lookup_voice_arg,
                              sizeof(g_lookup_voice_arg), &voice_bytes);
        }
        g_lookup_voice_arg.text = g_lookup_voice_id;
        g_lookup_voice_arg.length = static_cast<std::uint32_t>(lookup.voice_id.size());
        effective_voice_arg = &g_lookup_voice_arg;
    }

    const HookMode mode = state.GetHookMode(HookId::gi_talk);
    if (mode == HookMode::observe_only || mode == HookMode::mirror_compare) {
        return CallOriginalGiTalk(text_arg, effective_voice_arg);
    }

    std::ostringstream out;
    out
        << "hook=gi_talk"
        << " original_text_arg=" << FormatPointer(text_arg)
        << " voice_key_arg=" << FormatPointer(voice_key_arg)
        << " rewritten_text=GBK:D2D1D7A2C8EB";
    LogHookEvent(HookId::gi_talk, out.str());

    if (!g_original_gi_talk) {
        state.SetHookError(HookId::gi_talk, "original giTalk trampoline is null");
        state.SetLastError("original giTalk trampoline is null");
        return 0;
    }

    return CallOriginalGiTalk(
        &g_injected_gi_talk_arg,
        effective_voice_arg);
}

void* GetReplacementForHook(const HookId id) {
    if (id == HookId::skin_mesh) return SkinMeshEntry();
    if (id == HookId::skeleton_pose) return SkeletonPoseEntry();
    if (id == HookId::script_query) return ScriptQueryEntry();
    switch (id) {
    case HookId::process_ui_event:
        return reinterpret_cast<void*>(&Hook_ProcessUiEvent);
    case HookId::handle_ui_message:
        return reinterpret_cast<void*>(&Hook_HandleUiMessageAndProcess);
    case HookId::ui_frame_manager_set_cursor:
        return reinterpret_cast<void*>(&Hook_UiFrameManagerSetCursor);
    case HookId::simulate_key_press_and_release:
        return reinterpret_cast<void*>(&Hook_SimulateKeyPressAndRelease);
    case HookId::process_inputs:
        return reinterpret_cast<void*>(&Hook_ProcessInputs);
    case HookId::update_input_device_state:
        return reinterpret_cast<void*>(&Hook_UpdateInputDeviceState);
    case HookId::initialize_direct_input:
        return reinterpret_cast<void*>(&Hook_InitializeDirectInput);
    case HookId::gi_talk:
        return reinterpret_cast<void*>(&Hook_GiTalk);
    case HookId::dialogue_text_show:
        return reinterpret_cast<void*>(&Hook_DialogueTextShow);
    default:
        if (void* replacement = GetGamepadControlReplacementForHook(id)) {
            return replacement;
        }
        if (void* replacement = GetCeguiRendererReplacementForHook(id)) {
            return replacement;
        }
        if (void* replacement = GetCeguiFontReplacementForHook(id)) {
            return replacement;
        }
        if (void* replacement = GetMinimapReplacementForHook(id)) {
            return replacement;
        }
        if (void* replacement = GetD3d9QualityReplacementForHook(id)) {
            return replacement;
        }
        if (void* replacement = GetBattleUiLayoutReplacementForHook(id)) {
            return replacement;
        }
        if (void* replacement = GetBinkVideoReplacementForHook(id)) {
            return replacement;
        }
        if (void* replacement = GetLooseFileReplacementForHook(id)) {
            return replacement;
        }
        if (void* replacement = GetMediaObservationReplacementForHook(id)) {
            return replacement;
        }
        if (void* replacement = GetCombatObservationReplacementForHook(id)) {
            return replacement;
        }
        if (void* replacement = GetProcessFailureReplacementForHook(id)) {
            return replacement;
        }
        if (void* replacement = GetMovementCollisionReplacementForHook(id)) {
            return replacement;
        }
        if (void* replacement = GetVrReplacementForHook(id)) return replacement;
        return GetCameraReplacementForHook(id);
    }
}

void SetOriginalTrampoline(const HookId id, void* trampoline) {
    if (id == HookId::skin_mesh) return SetSkinMeshOriginal(trampoline);
    if (id == HookId::skeleton_pose) return SetSkeletonPoseOriginal(trampoline);
    if (id == HookId::script_query) return SetScriptQueryOriginal(trampoline);
    switch (id) {
    case HookId::process_ui_event:
        g_original_process_ui_event = reinterpret_cast<ProcessUiEventFn>(trampoline);
        break;
    case HookId::handle_ui_message:
        g_original_handle_ui_message = reinterpret_cast<HandleUiMessageAndProcessFn>(trampoline);
        break;
    case HookId::ui_frame_manager_set_cursor:
        g_original_ui_frame_manager_set_cursor =
            reinterpret_cast<UiFrameManagerSetCursorFn>(trampoline);
        break;
    case HookId::simulate_key_press_and_release:
        g_original_simulate_key_press_and_release =
            reinterpret_cast<SimulateKeyPressAndReleaseFn>(trampoline);
        break;
    case HookId::process_inputs:
        g_original_process_inputs = reinterpret_cast<ProcessInputsFn>(trampoline);
        break;
    case HookId::update_input_device_state:
        g_original_update_input_device_state =
            reinterpret_cast<UpdateInputDeviceStateFn>(trampoline);
        break;
    case HookId::initialize_direct_input:
        g_original_initialize_direct_input =
            reinterpret_cast<InitializeDirectInputFn>(trampoline);
        break;
    case HookId::gi_talk:
        g_original_gi_talk = reinterpret_cast<GiTalkFn>(trampoline);
        break;
    case HookId::dialogue_text_show:
        g_original_dialogue_text_show =
            reinterpret_cast<DialogueTextShowFn>(trampoline);
        break;
    default:
        SetVrOriginalTrampoline(id, trampoline);
        SetCeguiRendererOriginalTrampoline(id, trampoline);
        SetCeguiFontOriginalTrampoline(id, trampoline);
        SetMinimapOriginalTrampoline(id, trampoline);
        SetD3d9QualityOriginalTrampoline(id, trampoline);
        SetBattleUiLayoutOriginalTrampoline(id, trampoline);
        SetBinkVideoOriginalTrampoline(id, trampoline);
        SetLooseFileOriginalTrampoline(id, trampoline);
        SetMediaObservationOriginalTrampoline(id, trampoline);
        SetCombatObservationOriginalTrampoline(id, trampoline);
        SetProcessFailureOriginalTrampoline(id, trampoline);
        SetMovementCollisionOriginalTrampoline(id, trampoline);
        SetCameraOriginalTrampoline(id, trampoline);
        SetGamepadControlOriginalTrampoline(id, trampoline);
        break;
    }
}

bool DispatchUiMessageCommand(
    const UiMessageCommand& command,
    std::string* error,
    bool* out_message_handled) {
    if (out_message_handled) {
        *out_message_handled = false;
    }
    if (!command.bypass_os_queue) {
        HWND hwnd = FindCurrentProcessWindow();
        if (!hwnd) {
            hwnd = GetForegroundWindow();
        }
        if (!hwnd) {
            if (error) {
                *error = "failed to resolve a target window for OS queue dispatch";
            }
            return false;
        }
        if (!PostMessageA(
                hwnd,
                command.msg,
                static_cast<WPARAM>(command.wparam),
                static_cast<LPARAM>(command.lparam))) {
            if (error) {
                *error = "PostMessageA failed: " + FormatWindowsError(GetLastError());
            }
            return false;
        }
        LogHookEvent(
            HookId::process_ui_event,
            std::string("dispatch_ui_message path=os_queue msg=") +
            DescribeWindowsMessage(command.msg));
        return true;
    }

    auto& state = GetRuntimeState();
    if (!state.UiDispatchReady() && !RefreshUiDispatchReady(error)) {
        if (error) {
            if (error->empty()) {
                *error = "ui dispatch seam is not ready yet";
            }
        }
        return false;
    }

    const DWORD game_thread_id =
        g_process_inputs_thread_id.load(std::memory_order_acquire);
    if (game_thread_id != 0 && game_thread_id == GetCurrentThreadId()) {
        return DispatchUiMessageOnGameThread(command, error, out_message_handled);
    }

    const auto ticket = g_main_thread_ui_queue.Push(command);
    // PAL4's menu loop can block in WaitMessage after it becomes idle. A
    // benign window message wakes that loop so Hook_ProcessInputs can drain
    // the queued command on the game thread without injecting OS input.
    if (const HWND window = FindCurrentProcessWindow()) {
        PostMessageA(window, WM_NULL, 0, 0);
    }
    return g_main_thread_ui_queue.Wait(
        ticket,
        kMainThreadUiDispatchTimeoutMs,
        out_message_handled,
        error);
}

bool DispatchSimulatedKey(
    const std::uint32_t virtual_key,
    const bool key_up,
    const bool bypass_os_queue,
    std::string* error,
    bool* out_message_handled) {
    UiMessageCommand command{};
    command.msg = key_up ? WM_KEYUP : WM_KEYDOWN;
    command.wparam = virtual_key;
    command.lparam = 0;
    command.bypass_os_queue = bypass_os_queue;
    return DispatchUiMessageCommand(command, error, out_message_handled);
}

bool RefreshUiDispatchReady(std::string* reason) {
    auto& state = GetRuntimeState();
    const bool previous = state.UiDispatchReady();
    if (previous) {
        if (reason) {
            *reason = {};
        }
        return true;
    }

    bool ready = false;
    std::string local_reason;

    const auto get_ui_frame_manager = ResolveRuntimeFunction<UiFrameManagerGetInstanceFn>(
        ida::kUiFrameManagerGetInstance);
    if (!get_ui_frame_manager) {
        local_reason = "UIFrameManager_GetInstance resolver is unavailable";
        ready = false;
    } else {
        void* ui_frame_manager = get_ui_frame_manager();
        if (!ui_frame_manager) {
            local_reason = "UIFrameManager_GetInstance returned null";
            ready = false;
        } else if (!state.HooksReady()) {
            local_reason = "bootstrap hooks are not ready";
            ready = false;
        } else {
            void* process_context = *reinterpret_cast<void**>(
                static_cast<unsigned char*>(ui_frame_manager) +
                ida::kUiFrameManagerProcessUiEventThisOffset);
            if (process_context) {
                ready = true;
            } else {
                local_reason = "uiFrameManager process context is null";
                ready = false;
            }
        }
    }

    if (ready) {
        state.SetUiDispatchReady(true);
    }
    if (reason) {
        *reason = ready ? std::string() : local_reason;
    }
    if (!previous && ready) {
        LogHookEvent(HookId::process_ui_event, std::string("ui_dispatch_ready=") + (ready ? "1" : "0"));
    }
    return ready;
}

std::uint32_t ReadCurrentPalivEntry() noexcept {
    const auto get_pal_game_iv = ResolveRuntimeFunction<PalGameIvGetInstanceFn>(
        ida::kPalGameIvGetInstance);
    if (!get_pal_game_iv) {
        return 0;
    }
    __try {
        auto* instance = static_cast<std::uint32_t*>(get_pal_game_iv());
        if (!instance) {
            return 0;
        }
        const std::uint32_t entry = instance[ida::kPalGameIvCurrentStateEntryIndex];
        GetRuntimeState().ObservePalivEntry(entry);
        return entry;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        GetRuntimeState().SetLastError("ReadCurrentPalivEntry trapped an SEH exception");
        return 0;
    }
}

}  // namespace pal4::inject
