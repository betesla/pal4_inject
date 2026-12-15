#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace pal4::inject {

inline constexpr std::wstring_view kPal4DatabasePath = L"gamedata/database/pal4db.db";
inline constexpr std::size_t kMaxPal4DatabaseBytes = 16 * 1024 * 1024;

struct Pal4DatabaseOverlay {
    std::string mod_id;
    std::string bytes;
};

struct Pal4DatabaseMerge {
    std::string bytes;
    std::string error;
    std::vector<std::string> conflicts;
    std::size_t conflict_count = 0;
};

// Each overlay is a full RW 1.1 database. Compare every overlay with the
// original, then take the first change to each (table, ID) in player priority.
Pal4DatabaseMerge MergePal4Databases(
    std::string_view original, std::span<const Pal4DatabaseOverlay> overlays);

}  // namespace pal4::inject
