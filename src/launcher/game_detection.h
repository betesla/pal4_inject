#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace pal4::inject::launcher {

enum class GamePlatform { manual, steam, cube, wegame };

struct GameLocation {
    GamePlatform platform;
    std::filesystem::path directory;
};

std::string PlatformName(GamePlatform platform);
std::string CpkRepairAdvice(GamePlatform platform);
inline constexpr auto kSetupPlatformFile = "mods/.pal4mods-setup/original/platform";
std::string PlatformId(GamePlatform platform);
std::vector<GameLocation> DetectGames();
// Empty unless this exact installation belongs to the current Steam client.
std::filesystem::path SteamClientForGame(const std::filesystem::path& directory);
// Only pre-marker installations fall back to matching registered directories.
GamePlatform InstalledPlatform(const std::filesystem::path& directory);

// Isolate machine registry access from manifest discovery and deduplication.
struct PlatformRoots {
    std::vector<std::filesystem::path> steam_clients;
    std::vector<std::filesystem::path> cube_clients;
    std::vector<std::filesystem::path> wegame_installs;
};
std::vector<GameLocation> DetectGamesFromRoots(const PlatformRoots& roots);
bool CanLaunchViaSteam(const std::filesystem::path& directory, const std::filesystem::path& steam,
                       const PlatformRoots& roots);

enum class CpkStatus { original, modified, missing, unreadable, extra };

struct CpkResult {
    std::string name;
    CpkStatus status;
    std::string expected_sha256;
    std::string actual_sha256;
    bool operator==(const CpkResult&) const = default;
};

std::string CpkStatusName(CpkStatus status);
std::string GameEdition(GamePlatform platform, const std::vector<CpkResult>& rows);
// Only mismatched, missing or unreadable files need risk acknowledgement.
std::string CpkWarnings(const std::vector<CpkResult>& rows);
// Called synchronously once per completed file. Includes additional CPKs.
using CpkProgress = std::function<void(std::size_t completed, std::size_t total, const CpkResult& result)>;
std::vector<CpkResult> CheckGameCpks(const std::filesystem::path& directory, const CpkProgress& progress = {});

}  // namespace pal4::inject::launcher
