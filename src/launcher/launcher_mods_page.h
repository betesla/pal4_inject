#pragma once

#include <filesystem>

namespace pal4::inject::launcher {

void DrawModsPage(std::filesystem::path& game_exe, bool& open_official_catalog);
void ReleaseModSupportWindow();

}  // namespace pal4::inject::launcher
