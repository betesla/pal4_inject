#include "legacy_mod_adapters.h"

#include "four_party_combat.h"
#include "media_observation_hooks.h"
#include "runtime_preferences.h"
#include "runtime_state.h"

namespace pal4::inject {
namespace {

constexpr HookId kLegacyFourPartyHooks[] = {
    HookId::process_ui_event, HookId::simulate_key_press_and_release,
    HookId::ui_frame_manager_set_cursor, HookId::player_control_update,
    HookId::main_camera_tail_follow_update, HookId::flush_main_camera_tail_yaw,
    HookId::set_camera_mode_script,
};
constexpr HookId kLegacyDialogueHooks[] = {HookId::gi_talk, HookId::audio_system_play_music};
constexpr HookId kLegacyGraphicsHooks[] = {
    HookId::d3d9_set_present_parameters, HookId::gi_play_movie,
    HookId::bink_player_open_video, HookId::bink_player_update_and_render,
};

template<class T>
T ReadLegacySetting(const nlohmann::json& values, const char* key, T fallback) {
    try {
        return values.value(key, fallback);
    } catch (const nlohmann::json::exception&) {
        return fallback;
    }
}

}  // namespace

std::optional<std::span<const HookId>> LegacyOfficialHooks(std::string_view feature) {
    if (feature == "four_party") return std::span<const HookId>(kLegacyFourPartyHooks);
    if (feature == "dialogue_volume") return std::span<const HookId>(kLegacyDialogueHooks);
    if (feature == "graphics") return std::span<const HookId>(kLegacyGraphicsHooks);
    return std::nullopt;
}

void PrepareLegacyModSettings(const mods::Installed& mod, InjectPersistedSettings& settings) {
    if (mod.manifest.kind != "official" || mod.manifest.required_hooks) return;
    // The session has already resolved and validated panel defaults.
    if (mod.manifest.feature == "four_party") {
        settings.four_party_combat = ReadLegacySetting(mod.settings, "use_four_party", true);
    } else if (mod.manifest.feature == "dialogue_volume") {
        settings.gi_talk_volume = ReadLegacySetting(mod.settings, "volume", 100.0F) / 100.0F;
    } else if (mod.manifest.feature == "graphics") {
        TryParseMsaaLevel(ReadLegacySetting(mod.settings, "msaa_level", std::string("off")), &settings.msaa_level);
        TryParseBinkScalingMode(ReadLegacySetting(mod.settings, "bink_scaling_mode", std::string("fit")),
                                &settings.bink_scaling_mode);
    }
}

LegacyModSettingChange::LegacyModSettingChange(const mods::Manifest& mod, std::string_view key) {
    if (mod.kind != "official" || mod.required_hooks) return;
    if (mod.feature == "four_party" && key == "use_four_party") field_ = Field::four_party;
    if (mod.feature == "dialogue_volume" && key == "volume") field_ = Field::dialogue_gain;
}

LegacyModSettingChange::~LegacyModSettingChange() {
    if (previous_four_party_) {
        try { ChangeFourPartyCombatMode(*previous_four_party_); } catch (...) {}
    }
}

bool LegacyModSettingChange::Prepare(const nlohmann::json& value, std::string& error) {
    if (field_ != Field::four_party) return true;
    const bool previous = GetRuntimeState().FourPartyCombatEnabled();
    if (!ChangeFourPartyCombatMode(value.get<bool>())) {
        error = "The current game build rejected the four-party change.";
        return false;
    }
    previous_four_party_ = previous;
    return true;
}

void LegacyModSettingChange::Commit(const nlohmann::json& value) {
    previous_four_party_.reset();
    if (field_ == Field::dialogue_gain) {
        ApplyGiTalkVolumePreference(value.get<float>() / 100.0F, false, false);
        RefreshActiveGiTalkVoiceVolume(nullptr);
    }
}

}  // namespace pal4::inject
