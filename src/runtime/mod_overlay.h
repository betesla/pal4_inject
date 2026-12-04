#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include <windows.h>
#include <nlohmann/json.hpp>

struct IDirect3DDevice9;

namespace pal4::inject {

struct ModOverlayEntry {
    std::string id;
    std::string name;
    nlohmann::json panel;
    nlohmann::json settings;
};

using ModOverlayApply = std::function<bool(std::string_view id, std::string_view field,
                                           const nlohmann::json& value, std::string& error)>;

void ConfigureModOverlay(std::vector<ModOverlayEntry> active, ModOverlayApply apply);
void RefreshModOverlaySetting(std::string_view id, std::string_view field,
                              const nlohmann::json& value);
void RenderModOverlay(IDirect3DDevice9* device, HWND window);
void InvalidateModOverlay(IDirect3DDevice9* device);
void ShutdownModOverlay(IDirect3DDevice9* device);
bool HandleModOverlayMessage(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
bool ModOverlayCapturesInput();

}  // namespace pal4::inject
