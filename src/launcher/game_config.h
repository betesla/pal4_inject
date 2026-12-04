#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace pal4::inject::launcher {

struct GameDisplayConfig {
    int fullscreen = 0;
    int widescreen = 0;
    int width = 800;
    int height = 600;
    int sync = 1;

    bool operator==(const GameDisplayConfig&) const = default;
};

// A missing file uses defaults. Unrecognized or unreadable data returns nullopt.
std::optional<GameDisplayConfig> LoadGameConfig(const std::filesystem::path& path);
bool SaveGameConfig(const std::filesystem::path& path, const GameDisplayConfig& display,
                    std::wstring* error);

}  // namespace pal4::inject::launcher
