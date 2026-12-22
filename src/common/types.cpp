#include "pal4inject/types.h"

#include <array>

namespace pal4::inject {
namespace {

template <typename Enum>
struct EnumName {
    Enum value;
    const char* name;
};

constexpr std::array<EnumName<CallingConvention>, 4> kCallingConventions{{
    {CallingConvention::cdecl_call, "cdecl"},
    {CallingConvention::stdcall_call, "stdcall"},
    {CallingConvention::thiscall_call, "thiscall"},
    {CallingConvention::fastcall_call, "fastcall"},
}};

constexpr std::array<EnumName<HookMode>, 4> kHookModes{{
    {HookMode::observe_only, "observe_only"},
    {HookMode::mirror_compare, "mirror_compare"},
    {HookMode::replace_with_fallback, "replace_with_fallback"},
    {HookMode::replace_strict, "replace_strict"},
}};

constexpr std::array<EnumName<MsaaLevel>, 4> kMsaaLevels{{
    {MsaaLevel::off, "off"},
    {MsaaLevel::x2, "2x"},
    {MsaaLevel::x4, "4x"},
    {MsaaLevel::x8, "8x"},
}};

constexpr std::array<EnumName<BinkScalingMode>, 2> kBinkScalingModes{{
    {BinkScalingMode::fit, "fit"},
    {BinkScalingMode::fill_width_crop, "fill_width_crop"},
}};

constexpr std::array<EnumName<ScriptMode>, 3> kScriptModes{{
    {ScriptMode::inherit, "inherit"},
    {ScriptMode::cs, "cs"},
    {ScriptMode::csb, "csb"},
}};

constexpr std::array<EnumName<HookId>, 56> kHookIds{{
    {HookId::process_ui_event, "process_ui_event"},
    {HookId::handle_ui_message, "handle_ui_message"},
    {HookId::simulate_key_press_and_release, "simulate_key_press_and_release"},
    {HookId::process_inputs, "process_inputs"},
    {HookId::update_input_device_state, "update_input_device_state"},
    {HookId::initialize_direct_input, "initialize_direct_input"},
    {HookId::gi_talk, "gi_talk"},
    {HookId::dialogue_text_show, "dialogue_text_show"},
    {HookId::cegui_renderer_constructor_2, "cegui_renderer_constructor_2"},
    {HookId::cegui_system_initialize, "cegui_system_initialize"},
    {HookId::load_font_file, "load_font_file"},
    {HookId::setup_minimap_texture, "setup_minimap_texture"},
    {HookId::camera_prepare, "camera_prepare"},
    {HookId::camera_run_single, "camera_run_single"},
    {HookId::camera_update_matrix, "camera_update_matrix"},
    {HookId::d3d9_set_present_parameters, "d3d9_set_present_parameters"},
    {HookId::pal4_main_wndproc, "pal4_main_wndproc"},
    {HookId::handle_player_input_events, "handle_player_input_events"},
    {HookId::player_control_update, "player_control_update"},
    {HookId::flush_main_camera_tail_yaw, "flush_main_camera_tail_yaw"},
    {HookId::set_camera_mode_script, "set_camera_mode_script"},
    {HookId::combat_console_set_image_position, "combat_console_set_image_position"},
    {HookId::combat_console_set_image_position_2, "combat_console_set_image_position_2"},
    {HookId::ui_show_combat_result, "ui_show_combat_result"},
    {HookId::render_text_and_image, "render_text_and_image"},
    {HookId::audio_system_play_music, "audio_system_play_music"},
    {HookId::gi_play_movie, "gi_play_movie"},
    {HookId::bink_player_open_video, "bink_player_open_video"},
    {HookId::bink_player_open_file, "bink_player_open_file"},
    {HookId::bink_player_update_and_render, "bink_player_update_and_render"},
    {HookId::loose_file_overlay, "loose_file_overlay"},
    {HookId::loose_file_exists, "loose_file_exists"},
    {HookId::loose_text_script_overlay, "loose_text_script_overlay"},
    {HookId::combat_handle_action, "combat_handle_action"},
    {HookId::combat_create_stunt_action, "combat_create_stunt_action"},
    {HookId::combat_execute_stunt, "combat_execute_stunt"},
    {HookId::combat_skill_damage, "combat_skill_damage"},
    {HookId::combat_system_end, "combat_system_end"},
    {HookId::crt_runtime_message, "crt_runtime_message"},
    {HookId::crt_message_box, "crt_message_box"},
    {HookId::movement_collision_check, "movement_collision_check"},
    {HookId::ui_frame_manager_set_cursor, "ui_frame_manager_set_cursor"},
    {HookId::rw_camera_begin_update, "rw_camera_begin_update"},
    {HookId::main_camera_tail_follow_update, "main_camera_tail_follow_update"},
    {HookId::vr_world_draw, "vr_world_draw"},
    {HookId::vr_ui_draw, "vr_ui_draw"},
    {HookId::vr_show_raster, "vr_show_raster"},
    {HookId::skin_mesh, "skin_mesh"},
    {HookId::skeleton_pose, "skeleton_pose"},
    {HookId::script_query, "script_query"},
    {HookId::vr_shutdown, "vr_shutdown"},
    {HookId::vr_minimap_draw, "vr_minimap_draw"},
    {HookId::vr_screen_effect_draw, "vr_screen_effect_draw"},
    {HookId::vr_sampler_state, "vr_sampler_state"},
    {HookId::vr_camera_task_init, "vr_camera_task_init"},
    {HookId::vr_device_release, "vr_device_release"},
}};

template <typename Enum, std::size_t N>
const char* FindEnumName(
    const Enum value,
    const std::array<EnumName<Enum>, N>& table) noexcept {
    for (const auto& entry : table) {
        if (entry.value == value) {
            return entry.name;
        }
    }
    return "unknown";
}

template <typename Enum, std::size_t N>
bool TryParseEnum(
    const std::string_view text,
    const std::array<EnumName<Enum>, N>& table,
    Enum* out) noexcept {
    if (!out) {
        return false;
    }
    for (const auto& entry : table) {
        if (text == entry.name) {
            *out = entry.value;
            return true;
        }
    }
    return false;
}

}  // namespace

const char* ToString(const CallingConvention cc) noexcept {
    return FindEnumName(cc, kCallingConventions);
}

const char* ToString(const HookMode mode) noexcept {
    return FindEnumName(mode, kHookModes);
}

const char* ToString(const MsaaLevel level) noexcept {
    return FindEnumName(level, kMsaaLevels);
}

const char* ToString(const BinkScalingMode mode) noexcept {
    return FindEnumName(mode, kBinkScalingModes);
}

const char* ToString(const ScriptMode mode) noexcept {
    return FindEnumName(mode, kScriptModes);
}

const char* ToString(const HookId id) noexcept {
    return FindEnumName(id, kHookIds);
}

bool TryParseHookMode(const std::string_view text, HookMode* out) noexcept {
    return TryParseEnum(text, kHookModes, out);
}

bool TryParseMsaaLevel(const std::string_view text, MsaaLevel* out) noexcept {
    return TryParseEnum(text, kMsaaLevels, out);
}

bool TryParseBinkScalingMode(
    const std::string_view text,
    BinkScalingMode* out) noexcept {
    return TryParseEnum(text, kBinkScalingModes, out);
}

bool TryParseScriptMode(const std::string_view text, ScriptMode* out) noexcept {
    return TryParseEnum(text, kScriptModes, out);
}

bool TryParseHookId(const std::string_view text, HookId* out) noexcept {
    return TryParseEnum(text, kHookIds, out);
}

std::optional<std::uint32_t> ScriptModeToCsbFlag(const ScriptMode mode) noexcept {
    switch (mode) {
    case ScriptMode::inherit:
        return std::nullopt;
    case ScriptMode::cs:
        return 0U;
    case ScriptMode::csb:
        return 1U;
    }
    return std::nullopt;
}

}  // namespace pal4::inject
