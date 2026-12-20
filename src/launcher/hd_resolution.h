#pragma once

#include "launcher_ui.h"

#include <algorithm>
#include <cstdint>
#include <string_view>

namespace pal4::inject::launcher {

inline bool NeedsHdResolutionPrompt(std::string_view enabled_id, const GameDisplayConfig& display) {
    if (enabled_id != "aither.widescreen_hd_redrawn" && enabled_id != "aither.widescreen_hd_frame_test" &&
        enabled_id != "aither.widescreen_hd_2k" && enabled_id != "aither.widescreen_hd") return false;

    // Match the MOD's IsAitherAspect, including 1366 x 768. The UI badge is less strict.
    const auto delta = std::int64_t{9} * display.width - std::int64_t{16} * display.height;
    return display.width <= 0 || display.height <= 0 || delta < -9 || delta > 9;
}

inline bool SetPrimaryHdResolution(LauncherUiState& state) {
    const auto primary = std::find_if(state.monitors.begin(), state.monitors.end(),
        [](const auto& monitor) { return monitor.primary; });
    if (primary == state.monitors.end()) return false;
    const int width = primary->desktop_width;
    if (width < 320 || width > 20000) return false;
    const int height = (width * 9 + 8) / 16;
    if (height < 240) return false;

    // Use the primary desktop width even if borderless output targets another monitor.
    const auto output = std::find_if(state.monitors.begin(), state.monitors.end(), [&](const auto& monitor) {
        return state.host_display.borderless && !state.host_display.monitor.empty() &&
               monitor.device_name == state.host_display.monitor;
    });
    const auto& modes = (output == state.monitors.end() ? primary : output)->resolutions;
    state.show_custom_resolution = std::find(modes.begin(), modes.end(), Resolution{width, height}) == modes.end();
    state.display.width = width;
    state.display.height = height;
    return true;
}

}  // namespace pal4::inject::launcher
