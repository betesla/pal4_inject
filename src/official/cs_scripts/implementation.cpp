#include <cstdint>
#include <windows.h>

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

bool RegisterCsBootstrap(const Pal4ModHostV1* host) {
    // Previous hosts call select_text_mode from their bootstrap bridge.
    if (host->struct_size < offsetof(Pal4ModHostV1, is_mod_active) + sizeof(host->is_mod_active)) return true;
    return host->subscribe(host->context, PAL4_MOD_EVENT_BOOTSTRAP, PAL4_MOD_BEFORE,
        [](void* data, const Pal4ModEventV1*) -> int32_t {
            const auto* api = static_cast<const Pal4ModHostV1*>(data);
            std::uint32_t flag = 0;
            const bool selected = SelectTextMode(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)), &flag) != 0;
            api->log(api->context, selected ? 0 : 2, selected ? "cs_mode_selected" : "cs_mode_selection_failed");
            return 0;
        }, const_cast<Pal4ModHostV1*>(host)) != 0;
}

const Pal4CsV1& LegacyCsImplementation() noexcept {
    static const Pal4CsV1 implementation{sizeof(Pal4CsV1), &SelectTextMode};
    return implementation;
}

}  // namespace pal4::inject
