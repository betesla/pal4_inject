#pragma once

#include <string>

namespace pal4::inject {

// 配音/音乐走 Mss32.dll（Miles）直接读磁盘，不经过资源管理器的 package seam，
// 所以内容 MOD 里的 gamedata/PALSound/*.mp3 默认不会被游戏读到。
// 这里在 Miles 的三个「接收文件名」的导出上做 IAT 重定向，把它们指到 MOD 内的同名文件。
bool InstallMilesAudioOverlay(std::string* error);
bool IsMilesAudioOverlayInstalled() noexcept;

}  // namespace pal4::inject
