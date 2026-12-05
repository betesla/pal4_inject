#pragma once

#include <memory>
#include <span>
#include <string>
#include <string_view>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace pal4::inject::launcher {

struct ImGuiImageResource {
    WORD id;
    RECT region;
};

struct ImGuiImage {
    struct ReleaseTexture {
        void operator()(void* value) const noexcept;
    };
    std::unique_ptr<void, ReleaseTexture> texture;
    unsigned width = 0;
    unsigned height = 0;
};

ImGuiImage LoadModSupportImage(std::string_view bytes);

using ImGuiFrameCallback = bool (*)(std::span<void* const> images, void* context);

bool RunImGuiHost(
    const wchar_t* title,
    int client_width,
    int client_height,
    std::span<const ImGuiImageResource> image_resources,
    ImGuiFrameCallback frame_callback,
    void* context,
    void (*release_images)(),
    std::wstring* error);

}  // namespace pal4::inject::launcher
