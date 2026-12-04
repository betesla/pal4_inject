#pragma once

#include <filesystem>
#include <span>
#include <string_view>

namespace pal4::inject::launcher {

// Returns false for a command handled by another console module.
// Recognized commands write one JSON value to stdout or throw on failure.
bool RunHostCommand(const std::filesystem::path& executable,
                    const std::filesystem::path& manager_root,
                    std::span<const std::wstring_view> args);

}  // namespace pal4::inject::launcher
