#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace pal4::inject {

// Compatibility-layer token written to AppCompatFlags\Layers so Windows stops
// DPI-virtualizing the game window (equivalent to Compatibility properties ->
// Change high DPI settings -> Override high DPI scaling behavior: Application).
inline constexpr wchar_t kDpiAwareLayer[] = L"HIGHDPIAWARE";

// Adds or removes HIGHDPIAWARE while preserving unrelated compatibility layers.
std::wstring UpdateDpiAwarenessLayer(std::wstring_view existing, bool enabled);

// Writes or removes the per-application compatibility layer for one executable.
bool SetExecutableDpiAwareness(const std::filesystem::path& executable, bool enabled,
                               std::wstring* error = nullptr);

// Adds or removes the layer for the selected executable and its sibling
// PAL4.exe / PAL4-LAA.exe so every display mode and launch path follows the
// user's high-DPI compatibility option.
bool SetGameDpiAwareness(const std::filesystem::path& executable, bool enabled,
                         std::wstring* error = nullptr);

}  // namespace pal4::inject
