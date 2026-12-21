#pragma once

#include <cstddef>
#include <filesystem>

namespace pal4::inject::launcher {

// Moves unlisted root entries into mods/rootelse after identifying the game.
std::size_t TidyGameDirectory(const std::filesystem::path& executable);
bool HasGameDirectoryBackup(const std::filesystem::path& executable);
std::size_t RestoreGameDirectory(const std::filesystem::path& executable);
// Only after the installer has validated the original snapshot. Platform
// repair may already have replaced or removed the installed game executable.
std::size_t RestoreSetupArchive(const std::filesystem::path& root);

}  // namespace pal4::inject::launcher
