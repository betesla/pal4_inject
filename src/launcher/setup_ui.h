#pragma once

#include <filesystem>

namespace pal4::inject::launcher {

// An empty directory opens the installer. A nonempty directory opens uninstall
// confirmation. Returns 0 on success, 1 on failure, and 2 if no action ran.
int RunSetupUi(const std::filesystem::path& uninstall_root);

}  // namespace pal4::inject::launcher
