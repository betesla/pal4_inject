#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "pal4inject/gamepad.h"
#include "pal4inject/ui_coordinate_space.h"

namespace pal4::inject {

enum class CallingConvention : std::uint8_t {
    cdecl_call = 0,
    stdcall_call,
    thiscall_call,
    fastcall_call,
};

enum class HookMode : std::uint8_t {
    observe_only = 0,
    mirror_compare,
    replace_with_fallback,
    replace_strict,
};

enum class MsaaLevel : std::uint8_t {
    off = 0,
    x2,
    x4,
    x8,
};

enum class BinkScalingMode : std::uint8_t {
    fit = 0,
    fill_width_crop,
};

enum class ScriptMode : std::uint8_t {
    inherit = 0,
    cs,
    csb,
};

enum class HookId : std::uint8_t {
    process_ui_event = 0,
    handle_ui_message,
    simulate_key_press_and_release,
    process_inputs,
    update_input_device_state,
    initialize_direct_input,
    gi_talk,
    dialogue_text_show,
    cegui_renderer_constructor_2,
    cegui_system_initialize,
    load_font_file,
    setup_minimap_texture,
    camera_prepare,
    camera_run_single,
    camera_update_matrix,
    d3d9_set_present_parameters,
    pal4_main_wndproc,
    handle_player_input_events,
    player_control_update,
    flush_main_camera_tail_yaw,
    set_camera_mode_script,
    combat_console_set_image_position,
    combat_console_set_image_position_2,
    ui_show_combat_result,
    render_text_and_image,
    audio_system_play_music,
    gi_play_movie,
    bink_player_open_video,
    bink_player_update_and_render,
    loose_file_overlay,
    loose_text_script_overlay,
    combat_handle_action,
    combat_create_stunt_action,
    combat_execute_stunt,
    combat_skill_damage,
    combat_system_end,
    crt_runtime_message,
    crt_message_box,
    movement_collision_check,
    ui_frame_manager_set_cursor,
    rw_camera_begin_update,
    main_camera_tail_follow_update,
    vr_world_draw,
    vr_ui_draw,
    vr_show_raster,
    vr_shutdown,
    vr_minimap_draw,
    vr_screen_effect_draw,
    vr_sampler_state,
    vr_camera_task_init,
    vr_device_release,
    loose_file_exists,
    bink_player_open_file,
    skeleton_pose,
    skin_mesh,
    script_query,
};

struct HookDescriptor {
    HookId id = HookId::process_ui_event;
    std::uint32_t ida_ea = 0;
    CallingConvention cc = CallingConvention::cdecl_call;
    HookMode mode = HookMode::observe_only;
    std::vector<std::uint8_t> expected_prologue;
    std::size_t patch_span = 0;
    void* replacement = nullptr;
    void* original_trampoline = nullptr;
    std::uint32_t bootstrap_order = 1000;
    bool bootstrap_required = false;
};

struct HookStatus {
    HookId id = HookId::process_ui_event;
    HookMode mode = HookMode::observe_only;
    HookMode preferred_active_mode = HookMode::replace_with_fallback;
    bool log_enabled = false;
    bool installed = false;
    std::uint64_t call_count = 0;
    std::string last_error;
};

struct UiMessageCommand {
    std::uint32_t msg = 0;
    std::uint32_t wparam = 0;
    std::uint32_t lparam = 0;
    bool bypass_os_queue = true;
};

struct RuntimeSnapshot {
    bool bootstrap_ready = false;
    bool hooks_ready = false;
    bool pipe_ready = false;
    bool ui_dispatch_ready = false;
    bool crash_handler_ready = false;
    std::uintptr_t main_module_base = 0;
    MsaaLevel msaa_level = MsaaLevel::off;
    BinkScalingMode bink_scaling_mode = BinkScalingMode::fit;
    float gi_talk_volume = 1.0F;
    bool gi_talk_volume_applied = false;
    std::string gi_talk_volume_summary;
    bool gamepad_enabled = true;
    bool gamepad_log_enabled = false;
    bool gamepad_modern_controls = true;
    bool gamepad_invert_camera_x = false;
    bool gamepad_invert_camera_y = false;
    bool gamepad_preserve_free_camera = false;
    float gamepad_run_threshold = 0.62F;
    float gamepad_fast_run_threshold = 0.88F;
    float gamepad_camera_sensitivity = 120.0F;
    bool gamepad_connected = false;
    GamepadInputContext gamepad_context = GamepadInputContext::gameplay;
    bool borderless_window_enabled = false;
    bool borderless_window_applied = false;
    std::string borderless_monitor;
    std::string borderless_window_summary;
    UiProfile active_ui_profile = UiProfile::centered_800x600;
    HookStatus process_ui_event{};
    std::uint32_t current_paliv_entry = 0;
    std::uint32_t last_paliv_entry_observed = 0;
    std::string last_ui_event;
    std::string last_error;
    std::string last_font_sync_summary;
    bool last_font_sync_ok = false;
    std::string last_crash_summary;
    std::string last_crash_report_path;
    std::string last_crash_dump_path;
    std::string event_log_tail;
    std::vector<HookStatus> active_hooks;
};

struct InputFrame {
    std::uint32_t frame_index = 0;
    std::vector<UiMessageCommand> commands;
};

struct InputManagerSnapshot {
    bool available = false;
    std::int32_t mouse_x = 0;
    std::int32_t mouse_y = 0;
    std::uint32_t button_mask = 0;
    std::uint32_t last_virtual_key = 0;
};

class IInputSource {
public:
    virtual ~IInputSource() = default;
    virtual InputFrame CaptureFrame() = 0;
};

const char* ToString(CallingConvention cc) noexcept;
const char* ToString(HookMode mode) noexcept;
const char* ToString(MsaaLevel level) noexcept;
const char* ToString(BinkScalingMode mode) noexcept;
const char* ToString(ScriptMode mode) noexcept;
const char* ToString(HookId id) noexcept;

bool TryParseHookMode(std::string_view text, HookMode* out) noexcept;
bool TryParseMsaaLevel(std::string_view text, MsaaLevel* out) noexcept;
bool TryParseBinkScalingMode(std::string_view text, BinkScalingMode* out) noexcept;
bool TryParseScriptMode(std::string_view text, ScriptMode* out) noexcept;
bool TryParseHookId(std::string_view text, HookId* out) noexcept;
std::optional<std::uint32_t> ScriptModeToCsbFlag(ScriptMode mode) noexcept;

}  // namespace pal4::inject
