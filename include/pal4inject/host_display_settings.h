#pragma once

#include <filesystem>
#include <string>

namespace pal4::inject {

struct HostDisplaySettings {
    bool borderless = false;
    std::string monitor;
    bool large_address_aware = false;
    // Opt-in compatibility layer: write HIGHDPIAWARE for the game executable so
    // Windows display scaling no longer enlarges the window. Off by default;
    // the launcher's window scaling already adapts to Windows DPI, and this
    // compatibility layer can break window placement on some systems.
    bool high_dpi = false;
    // Legacy value written by preview builds that scaled config.cfg down for
    // Windows DPI. Read once to recover the selected physical resolution; new
    // files omit it because the game now runs with a per-app DPI override.
    int legacy_config_scale = 100;
    bool launch_via_steam = false;

    bool operator==(const HostDisplaySettings&) const = default;
};

HostDisplaySettings LoadHostDisplaySettings(const std::filesystem::path& game_root);
bool SaveHostDisplaySettings(const std::filesystem::path& game_root,
    const HostDisplaySettings& settings, std::wstring* error);

}  // namespace pal4::inject
