#pragma once

#include <pal4mods/official_features.h>
#include <pal4mods/official_vr.h>

namespace pal4::inject {

bool RegisterDialogueSettings(const Pal4ModHostV1* host);
const Pal4DialogueVolumeV1& LegacyDialogueImplementation();
const Pal4GraphicsV1& LegacyGraphicsImplementation() noexcept;
const Pal4FourPartyV1& LegacyFourPartyImplementation() noexcept;
bool RegisterCsBootstrap(const Pal4ModHostV1* host);
const Pal4CsV1& LegacyCsImplementation() noexcept;
const Pal4GamepadV1& LegacyGamepadImplementation() noexcept;
const Pal4WidescreenV1& LegacyWidescreenImplementation() noexcept;
bool RegisterVrSettings(const Pal4ModHostV1* host);
const Pal4SteamVrV1& LegacySteamVrImplementation() noexcept;

}  // namespace pal4::inject
