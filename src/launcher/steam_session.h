#pragma once
#include <filesystem>

namespace pal4::inject::launcher {
// Returns an error message, or nullptr after the game exits.
const wchar_t* LaunchWithSteamTime(const std::filesystem::path& game, const std::filesystem::path& steam);
}
