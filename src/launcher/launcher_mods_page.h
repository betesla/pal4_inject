#pragma once

#include <filesystem>

namespace pal4::inject::launcher {

struct GameDisplayConfig;
bool ModTransferRunning();
// True only when the user accepts the post-enable resolution prompt.
bool DrawModsPage(const std::filesystem::path& game_exe, bool& open_official_catalog, const GameDisplayConfig& display);
void ReleaseModsPage();

}  // namespace pal4::inject::launcher
