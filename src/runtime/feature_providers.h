#pragma once

#include <cstdint>
#include <string_view>

#include <pal4mods/official_features.h>
#include <pal4mods/official_vr.h>

namespace pal4::inject {

const Pal4BorderlessV1* BorderlessProvider() noexcept;
const Pal4DialogueVolumeV1* DialogueVolumeProvider() noexcept;
const Pal4CameraPitchV1* CameraPitchProvider() noexcept;
const Pal4GraphicsV1* GraphicsProvider() noexcept;
const Pal4FourPartyV1* FourPartyProvider() noexcept;
const Pal4GamepatchV1* GamepatchProvider() noexcept;
const Pal4CsV1* CsProvider() noexcept;
const Pal4GamepadV1* GamepadProvider() noexcept;
const Pal4WidescreenV1* WidescreenProvider() noexcept;
const Pal4SteamVrV1* SteamVrProvider() noexcept;

std::uint32_t FeatureInterfaceId(std::string_view feature) noexcept;
bool IsFeatureInterfaceValid(std::uint32_t id, const void* table, std::uint32_t size) noexcept;
void PublishFeatureInterface(std::uint32_t id, const void* table) noexcept;

}  // namespace pal4::inject
