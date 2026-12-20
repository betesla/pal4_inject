#pragma once

#include "pal4inject/host_display_settings.h"

#include <filesystem>
#include <string>
#include <vector>

#include "game_config.h"

namespace pal4::inject::launcher {

struct Resolution {
    int width = 800;
    int height = 600;

    bool operator==(const Resolution& other) const noexcept {
        return width == other.width && height == other.height;
    }

    bool operator<(const Resolution& other) const noexcept {
        return width != other.width ? width < other.width : height < other.height;
    }
};

struct MonitorDisplayInfo {
    std::string device_name;
    std::string display_name;
    int x = 0;
    int y = 0;
    int desktop_width = 0;
    int desktop_height = 0;
    int scale_percent = 100;
    bool primary = false;
    std::vector<Resolution> resolutions;
};

enum class LauncherStartPage { game, installed_mods, official_catalog, development, usage };

struct LauncherUiState {
    std::filesystem::path game_exe;
    std::filesystem::path runtime_dll;
    std::filesystem::path config_path;
    std::filesystem::path manager_directory;
    GameDisplayConfig display;
    HostDisplaySettings host_display;
    std::string display_feedback;
    std::vector<MonitorDisplayInfo> monitors;
    bool show_custom_resolution = false;
    bool accepted = false;
    LauncherStartPage start_page = LauncherStartPage::game;
    std::filesystem::path update_stage;
};

bool SaveLauncherDisplaySettings(const LauncherUiState& state, std::wstring* error);

// Windows display scaling read for the selected borderless monitor, or the
// primary monitor when the game uses an ordinary window or exclusive fullscreen.
int AutoWindowScalePercent(const LauncherUiState& state);
// Scale applied to the resolution written to config.cfg. Borderless and
// exclusive fullscreen modes use physical pixels and never convert.
int ConfigScalePercent(const LauncherUiState& state);

using SelectGameCallback = void (*)(LauncherUiState*, const std::filesystem::path&);

bool RunLauncherUi(
    LauncherUiState* state,
    SelectGameCallback select_game,
    std::wstring* error);

}  // namespace pal4::inject::launcher
