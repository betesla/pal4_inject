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
// Target path used for the downloaded Microsoft Visual C++ 2015-2022 (x86) installer.
std::filesystem::path VcRedistTargetPath();
// Downloads vc_redist.x86.exe from Microsoft, verifies its Authenticode publisher and returns
// the local path. Never runs the installer.
std::filesystem::path DownloadVcRedist(const SetupProgress& progress);
// Verifies the Microsoft Authenticode signature of installer, then launches it elevated via
// ShellExecuteEx. The Windows installer UI stays interactive; nothing is installed silently.
void RunVcRedist(const std::filesystem::path& installer);
void InstallManager(const SetupOptions& options, const SetupProgress& progress);
void UninstallManager(const std::filesystem::path& root, const SetupProgress& progress);
}  // namespace pal4::inject::launcher
