#include "../src/official/legacy_features.h"
#include "pal4mods/gamepad_routing.h"
#include "pal4inject/gamepad.h"
#include "../src/runtime/gamepad_host_bridge.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstring>
static uint32_t PAL4_MOD_CALL Setting(void*, const char* key, char* out, uint32_t cap) {
    const char* text = std::strcmp(key, "modern_controls") == 0 ? "false" :
        std::strcmp(key, "camera_sensitivity") == 0 ? "160.0" : nullptr;
    if (!text) return 0;
    const auto size = static_cast<uint32_t>(std::strlen(text) + 1);
    if (out && cap >= size) std::memcpy(out, text, size);
    return size;
}
using namespace pal4::inject;
int main() {
    const auto& base = LegacyGamepadImplementation();
    assert(base.struct_size >= sizeof(Pal4GamepadRoutingV1));
    const auto& ext = *reinterpret_cast<const Pal4GamepadRoutingV1*>(&base);
    Pal4ModHostV1 host{};
    host.get_setting = &Setting;
    BindGamepadSettingsHost(&host);
    GamepadOwnedSettings settings{};
    assert(ReadOfficialGamepadSettings(&settings));
    assert(!settings.modern && settings.sensitivity == 160.0f && settings.run_threshold == 0.62f);
    BindGamepadSettingsHost(nullptr);
    for (int gameplay = 0; gameplay < 2; ++gameplay)
        for (int menu = 0; menu < 2; ++menu)
            for (int standalone = 0; standalone < 2; ++standalone)
                assert(ext.context(gameplay, menu, standalone) == static_cast<int>(
                    ResolveGamepadInputContext(gameplay != 0, menu != 0, standalone != 0)));
    for (int context = 0; context < 3; ++context) {
        for (int button = 0; button < static_cast<int>(Xbox360Button::count); ++button)
            for (int combat = 0; combat < 2; ++combat)
                assert(ext.action(button, static_cast<int>(GamepadAction::confirm), context, combat, 0) ==
                    static_cast<int>(ResolveGamepadActionForContext(static_cast<Xbox360Button>(button),
                    GamepadAction::confirm, static_cast<GamepadInputContext>(context), combat != 0, false)));
        for (int menu = 0; menu < 2; ++menu)
            assert(ext.dpad_mode(context, menu, 0, 0) == static_cast<int>(
                SelectGamepadDpadNavigationMode(static_cast<GamepadInputContext>(context), menu != 0, false, false)));
    }
    for (int direction = 0; direction < 4; ++direction)
        assert(ext.dpad_action(direction) == static_cast<int>(SelectGameplayDpadAction(
            static_cast<GamepadDpadDirection>(direction))));
}
