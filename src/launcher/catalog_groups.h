#pragma once

#include "../mods/store.h"

#include <string_view>
#include <unordered_map>

namespace pal4::inject::launcher {

// Presentation only: even entries with the same display name may have
// different homepages and signing keys. Never share trust between rows.
struct CatalogGroup {
    std::string author;
    std::vector<const mods::CatalogEntry*> entries;
};

// Borrow the input rows for the current frame, in first-appearance order.
inline std::vector<CatalogGroup> GroupCatalog(const std::vector<mods::CatalogEntry>& entries,
                                               const mods::CatalogEntry* source = nullptr) {
    std::vector<CatalogGroup> groups;
    std::unordered_map<std::string_view, std::size_t> positions;
    const auto append = [&](const mods::CatalogEntry& entry) {
        const auto [it, added] = positions.try_emplace(entry.author, groups.size());
        if (added) groups.push_back({entry.author, {}});
        groups[it->second].entries.push_back(&entry);
    };
    if (source) append(*source);
    for (const auto& entry : entries) append(entry);
    return groups;
}

}  // namespace pal4::inject::launcher
