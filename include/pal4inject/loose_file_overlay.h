#pragma once

#include <filesystem>
#include <optional>
#include <string_view>

#include "pal4inject/types.h"

namespace pal4::inject {

bool IsLooseFileOverlayActiveMode(HookMode mode) noexcept;
std::optional<std::filesystem::path> NormalizeLooseResourcePath(
    std::string_view resource_path);
std::optional<std::filesystem::path> NormalizeBinkResourcePath(std::string_view request);
std::filesystem::path LooseFileLoadLogPath(const std::filesystem::path& game_root);
bool ValidateLoosePackageFile(
    std::string_view resource_path,
    const std::filesystem::path& file_path,
    std::string* rejection_reason);
}  // namespace pal4::inject
