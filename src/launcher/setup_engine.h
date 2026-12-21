#pragma once

#include "game_detection.h"

#include <filesystem>
#include <functional>
#include <string>

namespace pal4::inject::launcher {
struct SetupOptions {
    std::filesystem::path directory;
    bool tidy = false;
    bool replace_dll = false;
    GamePlatform platform = GamePlatform::manual;
    bool accept_cpk_risk = false;
    // GUI approval covers only the exact scan the player reviewed.
    std::vector<CpkResult> reviewed_cpks;
};
using SetupProgress = std::function<void(const std::string& message, float fraction)>;
bool HasDllConflict(const std::filesystem::path& root);
void InstallManager(const SetupOptions& options, const SetupProgress& progress);
void UninstallManager(const std::filesystem::path& root, const SetupProgress& progress);
}  // namespace pal4::inject::launcher
