#include <cstdint>

#include "pal4inject/script_mode_override.h"
#include "pal4mods/official_features.h"

namespace pal4::inject {
namespace {

std::int32_t PAL4_MOD_CALL SelectTextMode(std::uintptr_t image_base, std::uint32_t* actual) {
    try {
        return TryWriteLocalScriptModeFlag(image_base, ScriptMode::cs, actual) ? 1 : 0;
    } catch (...) {
        return 0;
    }
}

}  // namespace

const Pal4CsV1& LegacyCsImplementation() noexcept {
    static const Pal4CsV1 implementation{sizeof(Pal4CsV1), &SelectTextMode};
    return implementation;
}

}  // namespace pal4::inject
