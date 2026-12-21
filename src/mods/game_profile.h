#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace pal4::mods {

inline constexpr std::uint64_t kOriginalGameSize = 5406720;
inline constexpr std::string_view kOriginalGameSha256 =
    "9b7f7824b47cb6a06893a544323bb4f9692a79321a052aeabb341ce4035f88c3";

struct GameProfile {
    std::string_view id;
    std::string_view name;
    std::string_view sha256;
    bool large_address_aware = false;
};

const GameProfile* IdentifyGame(const std::filesystem::path& executable) noexcept;
const GameProfile* IdentifyRunningGame(const std::filesystem::path& executable) noexcept;
std::filesystem::path LaunchExecutable(const std::filesystem::path& original, bool laa);
bool InstallProxy(const std::filesystem::path& executable,
                  const std::filesystem::path& payload_root, std::string& error);
bool EnsureProxy(const std::filesystem::path& executable,
                 const std::filesystem::path& payload_root, std::string& error);

}  // namespace pal4::mods
