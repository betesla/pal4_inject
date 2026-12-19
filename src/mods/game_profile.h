#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace pal4::mods {

struct GameProfile {
    std::string_view id;
    std::string_view name;
    std::string_view sha256;
    bool large_address_aware = false;
};

const GameProfile* IdentifyGame(const std::filesystem::path& executable) noexcept;
const GameProfile* IdentifyRunningGame(const std::filesystem::path& executable) noexcept;
std::filesystem::path LaunchExecutable(const std::filesystem::path& original, bool laa);
bool HasGameResources(const std::filesystem::path& directory);
bool PrepareGameExecutable(const std::filesystem::path& executable,
                           const std::filesystem::path& payload_root, std::string& error);
bool InstallProxy(const std::filesystem::path& executable,
                  const std::filesystem::path& payload_root, std::string& error);
bool EnsureProxy(const std::filesystem::path& executable,
                 const std::filesystem::path& payload_root, std::string& error);

}  // namespace pal4::mods
