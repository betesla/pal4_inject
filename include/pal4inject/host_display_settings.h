#pragma once

#include <filesystem>
#include <string>

namespace pal4::inject {

struct HostDisplaySettings {
    bool borderless = false;
    std::string monitor;
    bool large_address_aware = false;
    // Write the per-application HIGHDPIAWARE compatibility layer so Windows
    // display scaling no longer enlarges the game window in any display mode.
    bool high_dpi = true;
    // Legacy value written by preview builds that scaled config.cfg down for
    // Windows DPI. Read once to recover the selected physical resolution; new
    // files omit it because the game now runs with a per-app DPI override.
    int legacy_config_scale = 100;

    bool operator==(const HostDisplaySettings&) const = default;
};

HostDisplaySettings LoadHostDisplaySettings(const std::filesystem::path& game_root);
bool SaveHostDisplaySettings(const std::filesystem::path& game_root,
    const HostDisplaySettings& settings, std::wstring* error);

}  // namespace pal4::inject
