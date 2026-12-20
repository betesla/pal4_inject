#pragma once

#include <string>
#include <string_view>

namespace pal4::mods {

inline constexpr char kOfficialCatalogUrl[] =
    "https://gitee.com/betesla/pal4_inject/raw/mod-catalog/catalog-v3.json";

inline constexpr char kOfficialConflictsUrl[] =
    "https://gitee.com/betesla/pal4_inject/raw/mod-catalog/conflicts.json";

inline std::string CurrentOfficialFeed(std::string source, std::string_view id) {
    constexpr std::string_view old_root = "https://gitee.com/betesla/pal4plus-mods/raw/main/feeds/";
    if (!id.starts_with("pal4plus.") || !source.starts_with(old_root)) return source;
    const auto name = std::string(id) + "/update.json";
    if (std::string_view(source).substr(old_root.size()) == name) {
        return "https://gitee.com/betesla/pal4plus-mods/raw/host-v2/feeds/" + name;
    }
    return source;
}

}  // namespace pal4::mods
