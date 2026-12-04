#include "feature_providers.h"

namespace pal4::inject {
namespace {

const Pal4BorderlessV1* borderless = nullptr;
const Pal4DialogueVolumeV1* dialogue = nullptr;
const Pal4CameraPitchV1* camera_pitch = nullptr;
const Pal4GraphicsV1* graphics = nullptr;
const Pal4FourPartyV1* four_party = nullptr;
const Pal4GamepatchV1* gamepatch = nullptr;
const Pal4CsV1* cs = nullptr;
const Pal4GamepadV1* gamepad = nullptr;
const Pal4WidescreenV1* widescreen = nullptr;
const Pal4SteamVrV1* steamvr = nullptr;

template<typename T>
const T* AsInterface(const void* table, std::uint32_t size) noexcept {
    if (!table || size < sizeof(T)) return nullptr;
    const auto* typed = static_cast<const T*>(table);
    return typed->struct_size >= sizeof(T) && typed->struct_size <= size ? typed : nullptr;
}

}  // namespace

const Pal4BorderlessV1* BorderlessProvider() noexcept { return borderless; }
const Pal4DialogueVolumeV1* DialogueVolumeProvider() noexcept { return dialogue; }
const Pal4CameraPitchV1* CameraPitchProvider() noexcept { return camera_pitch; }
const Pal4GraphicsV1* GraphicsProvider() noexcept { return graphics; }
const Pal4FourPartyV1* FourPartyProvider() noexcept { return four_party; }
const Pal4GamepatchV1* GamepatchProvider() noexcept { return gamepatch; }
const Pal4CsV1* CsProvider() noexcept { return cs; }
const Pal4GamepadV1* GamepadProvider() noexcept { return gamepad; }
const Pal4WidescreenV1* WidescreenProvider() noexcept { return widescreen; }
const Pal4SteamVrV1* SteamVrProvider() noexcept { return steamvr; }

std::uint32_t FeatureInterfaceId(std::string_view feature) noexcept {
    if (feature == "borderless") return PAL4_FEATURE_BORDERLESS_V1;
    if (feature == "dialogue_volume") return PAL4_FEATURE_DIALOGUE_V1;
    if (feature == "camera_pitch") return PAL4_FEATURE_CAMERA_PITCH_V1;
    if (feature == "graphics") return PAL4_FEATURE_GRAPHICS_V1;
    if (feature == "four_party") return PAL4_FEATURE_FOUR_PARTY_V1;
    if (feature == "gamepatch") return PAL4_FEATURE_GAMEPATCH_V1;
    if (feature == "cs_scripts") return PAL4_FEATURE_CS_V1;
    if (feature == "gamepad") return PAL4_FEATURE_GAMEPAD_V1;
    if (feature == "widescreen") return PAL4_FEATURE_WIDESCREEN_V1;
    if (feature == "steamvr") return PAL4_FEATURE_STEAMVR_V1;
    return 0;
}

bool IsFeatureInterfaceValid(std::uint32_t id, const void* table, std::uint32_t size) noexcept {
    switch (id) {
    case PAL4_FEATURE_BORDERLESS_V1: {
        const auto* api = AsInterface<Pal4BorderlessV1>(table, size);
        return !borderless && api && api->force_windowed && api->apply;
    }
    case PAL4_FEATURE_DIALOGUE_V1: {
        const auto* api = AsInterface<Pal4DialogueVolumeV1>(table, size);
        return !dialogue && api && api->apply_gain && api->is_voice && api->key_step &&
            api->step_gain && api->show_osd && api->snapshot_osd;
    }
    case PAL4_FEATURE_CAMERA_PITCH_V1: {
        const auto* api = AsInterface<Pal4CameraPitchV1>(table, size);
        return !camera_pitch && api && api->install && api->clamp;
    }
    case PAL4_FEATURE_GRAPHICS_V1: {
        const auto* api = AsInterface<Pal4GraphicsV1>(table, size);
        return !graphics && api && api->requested_msaa && api->choose_msaa && api->video_rect;
    }
    case PAL4_FEATURE_FOUR_PARTY_V1: {
        const auto* api = AsInterface<Pal4FourPartyV1>(table, size);
        return !four_party && api && api->install && api->change && api->input && api->controller_y && api->owns_layout;
    }
    case PAL4_FEATURE_GAMEPATCH_V1: {
        const auto* api = AsInterface<Pal4GamepatchV1>(table, size);
        return !gamepatch && api && api->find;
    }
    case PAL4_FEATURE_CS_V1: {
        const auto* api = AsInterface<Pal4CsV1>(table, size);
        return !cs && api && api->select_text_mode;
    }
    case PAL4_FEATURE_GAMEPAD_V1: {
        const auto* api = AsInterface<Pal4GamepadV1>(table, size);
        return !gamepad && api && api->read;
    }
    case PAL4_FEATURE_WIDESCREEN_V1: {
        const auto* api = AsInterface<Pal4WidescreenV1>(table, size);
        return !widescreen && api && api->profile_count && api->profile && api->rule;
    }
    case PAL4_FEATURE_STEAMVR_V1: {
        const auto* api = AsInterface<Pal4SteamVrV1>(table, size);
        return !steamvr && api && api->create && api->release && api->initialize &&
            api->wait_frame && api->submit && api->show_panel && api->hide_panel &&
            api->clear_frame && api->recommended_size && api->input_available &&
            api->frame_stats && api->relative_head && api->eye_to_head && api->projection_raw;
    }
    default:
        return false;
    }
}

void PublishFeatureInterface(std::uint32_t id, const void* table) noexcept {
    switch (id) {
    case PAL4_FEATURE_BORDERLESS_V1:
        borderless = static_cast<const Pal4BorderlessV1*>(table);
        break;
    case PAL4_FEATURE_DIALOGUE_V1:
        dialogue = static_cast<const Pal4DialogueVolumeV1*>(table);
        break;
    case PAL4_FEATURE_CAMERA_PITCH_V1:
        camera_pitch = static_cast<const Pal4CameraPitchV1*>(table);
        break;
    case PAL4_FEATURE_GRAPHICS_V1:
        graphics = static_cast<const Pal4GraphicsV1*>(table);
        break;
    case PAL4_FEATURE_FOUR_PARTY_V1:
        four_party = static_cast<const Pal4FourPartyV1*>(table);
        break;
    case PAL4_FEATURE_GAMEPATCH_V1:
        gamepatch = static_cast<const Pal4GamepatchV1*>(table);
        break;
    case PAL4_FEATURE_CS_V1:
        cs = static_cast<const Pal4CsV1*>(table);
        break;
    case PAL4_FEATURE_GAMEPAD_V1:
        gamepad = static_cast<const Pal4GamepadV1*>(table);
        break;
    case PAL4_FEATURE_WIDESCREEN_V1:
        widescreen = static_cast<const Pal4WidescreenV1*>(table);
        break;
    case PAL4_FEATURE_STEAMVR_V1:
        steamvr = static_cast<const Pal4SteamVrV1*>(table);
        break;
    }
}

}  // namespace pal4::inject
