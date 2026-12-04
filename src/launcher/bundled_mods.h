#pragma once

#include <filesystem>

namespace pal4::inject::launcher {

bool HasBundledMods(const std::filesystem::path& manager_directory);
bool ProvisionBundledMods(const std::filesystem::path& executable,
                          const std::filesystem::path& manager_directory);

}  // namespace pal4::inject::launcher
