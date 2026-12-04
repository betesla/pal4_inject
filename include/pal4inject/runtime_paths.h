#pragma once

#include <filesystem>

namespace pal4::inject {

inline constexpr wchar_t kModDataDirectoryName[] = L"mods";
inline constexpr wchar_t kLegacyDataDirectoryName[] = L"pal4_inject";

std::filesystem::path PackagedPayloadDirectory(const std::filesystem::path& install_dir);
std::filesystem::path InstalledModsDirectory(const std::filesystem::path& game_dir);
std::filesystem::path PackagedRuntimeDllPath(const std::filesystem::path& install_dir);
std::filesystem::path PackagedCliPath(const std::filesystem::path& install_dir);
bool IsLauncherExecutableName(const std::filesystem::path& path);
std::filesystem::path InjectModuleDirectory();
std::filesystem::path InjectDataDirectory();
std::filesystem::path RuntimeLogPath();
std::filesystem::path CrashArtifactDirectory();

}  // namespace pal4::inject
