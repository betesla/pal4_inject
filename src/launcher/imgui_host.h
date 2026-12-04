#pragma once

#include <span>
#include <string>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace pal4::inject::launcher {

struct ImGuiImageResource {
    WORD id;
    RECT region;
};

using ImGuiFrameCallback = bool (*)(std::span<void* const> images, void* context);

bool RunImGuiHost(
    const wchar_t* title,
    int client_width,
    int client_height,
    std::span<const ImGuiImageResource> image_resources,
    ImGuiFrameCallback frame_callback,
    void* context,
    std::wstring* error);

}  // namespace pal4::inject::launcher
