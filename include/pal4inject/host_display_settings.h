#pragma once

#include <filesystem>
#include <string>

namespace pal4::inject {

struct HostDisplaySettings {
    bool borderless = false;
    std::string monitor;
    bool large_address_aware = false;

    bool operator==(const HostDisplaySettings&) const = default;
};

HostDisplaySettings LoadHostDisplaySettings(const std::filesystem::path& game_root);
bool SaveHostDisplaySettings(const std::filesystem::path& game_root,
    const HostDisplaySettings& settings, std::wstring* error);

}  // namespace pal4::inject
