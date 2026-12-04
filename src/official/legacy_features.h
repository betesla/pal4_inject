#pragma once

#include <pal4mods/official_features.h>
#include <pal4mods/official_vr.h>

namespace pal4::inject {

const Pal4BorderlessV1& LegacyBorderlessImplementation() noexcept;
const Pal4DialogueVolumeV1& LegacyDialogueImplementation();
const Pal4CameraPitchV1& LegacyCameraPitchImplementation() noexcept;
const Pal4GraphicsV1& LegacyGraphicsImplementation() noexcept;
const Pal4FourPartyV1& LegacyFourPartyImplementation() noexcept;
const Pal4GamepatchV1& LegacyGamepatchImplementation() noexcept;
const Pal4CsV1& LegacyCsImplementation() noexcept;
const Pal4GamepadV1& LegacyGamepadImplementation() noexcept;
const Pal4WidescreenV1& LegacyWidescreenImplementation() noexcept;
const Pal4SteamVrV1& LegacySteamVrImplementation() noexcept;

}  // namespace pal4::inject
