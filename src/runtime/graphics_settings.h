#pragma once
#include "feature_providers.h"
#include "runtime_state.h"
#include "pal4mods/graphics_video.h"
namespace pal4::inject {
inline bool OfficialGraphicsSettings(std::int32_t* msaa, std::int32_t* scaling) {
    const auto* base = GraphicsProvider();
    if (!base || base->struct_size < sizeof(Pal4GraphicsVideoV1)) return false;
    const auto* ext = reinterpret_cast<const Pal4GraphicsVideoV1*>(base);
    return ext->settings && ext->settings(msaa, scaling);
}
inline MsaaLevel EffectiveMsaaLevel() {
    std::int32_t msaa = 0, scaling = 0;
    return OfficialGraphicsSettings(&msaa, &scaling) ? static_cast<MsaaLevel>(msaa)
                                                    : GetRuntimeState().GetMsaaLevel();
}
inline BinkScalingMode EffectiveBinkScalingMode() {
    std::int32_t msaa = 0, scaling = 0;
    return OfficialGraphicsSettings(&msaa, &scaling) ? static_cast<BinkScalingMode>(scaling)
                                                    : GetRuntimeState().GetBinkScalingMode();
}
}
