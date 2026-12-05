#include "four_party_combat.h"
#include "four_party_hud.h"

#include "feature_providers.h"
#include "hook_logging.h"
#include "mod_session.h"
#include "runtime_preferences.h"
#include "runtime_state.h"

namespace pal4::inject {
namespace {

bool enabled = false;

void PAL4_MOD_CALL Log(const char* message) {
    if (message) AppendCriticalHookEventLog(message);
}

int32_t PAL4_MOD_CALL Enabled() {
    return GetRuntimeState().FourPartyCombatEnabled();
}

int32_t PAL4_MOD_CALL SaveEnabled(int32_t value) {
    std::string error;
    if (IsModSession()) {
        if (SaveModSetting("pal4plus.four_party", "use_four_party", value ? "true" : "false", error)) return 1;
    } else {
        const bool previous = GetRuntimeState().FourPartyCombatEnabled();
        if (ChangeFourPartyCombatMode(value != 0)) {
            if (SavePersistedRuntimePreferences(&error)) return 1;
            ChangeFourPartyCombatMode(previous);
        }
    }
    if (!error.empty()) AppendCriticalHookEventLog("four_party_combat settings save failed: " + error);
    return 0;
}

int32_t PAL4_MOD_CALL WidescreenViewport() {
    const auto mode = GetRuntimeState().GetHookMode(HookId::cegui_renderer_constructor_2);
    return mode != HookMode::observe_only && mode != HookMode::mirror_compare;
}

}  // namespace

bool InstallFourPartyCombat(std::string* error) {
    const auto* provider = FourPartyProvider();
    if (!provider) return false;
    static const Pal4FourPartyHostV1 host{sizeof(Pal4FourPartyHostV1),
        GetRuntimeState().MainModuleBase(), &Log, &Enabled, &SaveEnabled, &WidescreenViewport};
    char message[256]{};
    enabled = provider->install(&host, message, sizeof(message)) != 0;
    if (error) *error = message;
    return enabled;
}

bool ChangeFourPartyCombatMode(bool value) {
    const auto* provider = FourPartyProvider();
    if (!provider || !enabled || !provider->change(value)) return false;
    GetRuntimeState().SetFourPartyCombatEnabled(value);
    return true;
}

bool HandleFourPartyInputMessage(std::uint32_t message, std::uintptr_t key, std::intptr_t data) {
    const auto* provider = FourPartyProvider();
    return enabled && provider && provider->input(message, key, data);
}

bool TryConsumeFourPartyGamepadY(bool pressed, bool just_pressed) {
    const auto* provider = FourPartyProvider();
    return enabled && provider && provider->controller_y(pressed, just_pressed);
}

bool FourPartyOwnsStatusCardLayout(const void* panel) noexcept {
    const auto* provider = FourPartyProvider();
    return enabled && provider && provider->owns_layout(panel);
}

}  // namespace pal4::inject
