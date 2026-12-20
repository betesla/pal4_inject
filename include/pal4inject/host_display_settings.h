#pragma once

#include <filesystem>
#include <string>

namespace pal4::inject {

struct HostDisplaySettings {
    bool borderless = false;
    std::string monitor;
    bool large_address_aware = false;
    // Windows display scaling preference for ordinary windowed mode:
    // 0 follows the Windows setting, otherwise a fixed percent (100 = no conversion).
    int window_scale = 0;
    // Scale actually applied the last time the manager wrote config.cfg.
    // 100 means the stored resolution is already a physical game window size.
    int config_scale = 100;

    bool operator==(const HostDisplaySettings&) const = default;
};

HostDisplaySettings LoadHostDisplaySettings(const std::filesystem::path& game_root);
bool SaveHostDisplaySettings(const std::filesystem::path& game_root,
    const HostDisplaySettings& settings, std::wstring* error);

}  // namespace pal4::inject
