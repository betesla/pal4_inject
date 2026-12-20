#pragma once

#include <filesystem>

namespace pal4::inject::launcher {

struct GameDisplayConfig;
// True only when the user accepts the post-enable resolution prompt.
bool DrawModsPage(std::filesystem::path& game_exe, bool& open_official_catalog, const GameDisplayConfig& display);
void ReleaseModSupportWindow();

}  // namespace pal4::inject::launcher
