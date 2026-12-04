#include <cstdint>
#include <cwchar>
#include <filesystem>
#include <limits>
#include <string>

#include "pal4inject/loose_file_overlay.h"
#include "pal4mods/official_features.h"

namespace pal4::inject {
namespace {

std::uint32_t PAL4_MOD_CALL FindGamePatch(const wchar_t* game_root, const char* resource,
                                          std::int32_t text, wchar_t* destination,
                                          std::uint32_t capacity) {
    if (destination && capacity) destination[0] = L'\0';
    if (!game_root || !resource) return 0;
    try {
        const auto root = std::filesystem::path(game_root);
        const auto candidate = text ? FindExistingLooseTextScriptFile(root, resource)
                                    : FindExistingLooseFile(root, resource);
        if (!candidate) return 0;
        const auto path = candidate->path.wstring();
        if (path.size() >= (std::numeric_limits<std::uint32_t>::max)()) return 0;
        const auto required = static_cast<std::uint32_t>(path.size() + 1);
        if (destination && capacity >= required) {
            std::wmemcpy(destination, path.c_str(), required);
        }
        return required;
    } catch (...) {
        return 0;
    }
}

}  // namespace

const Pal4GamepatchV1& LegacyGamepatchImplementation() noexcept {
    static const Pal4GamepatchV1 implementation{sizeof(Pal4GamepatchV1), &FindGamePatch};
    return implementation;
}

}  // namespace pal4::inject
