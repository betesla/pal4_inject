#include <algorithm>
#include <cstdint>

#include "pal4mods/official_features.h"
#include "pal4inject/aspect_ratio_layout.h"
#include "pal4inject/types.h"

namespace pal4::inject {
namespace {

std::int32_t PAL4_MOD_CALL RequestedMsaa(std::int32_t level) {
    switch (static_cast<MsaaLevel>(level)) {
    case MsaaLevel::off: return 1;
    case MsaaLevel::x2: return 2;
    case MsaaLevel::x4: return 4;
    case MsaaLevel::x8: return 8;
    }
    return 1;
}

std::int32_t PAL4_MOD_CALL ChooseMsaa(std::int32_t level, std::int32_t supported_type,
                                      std::int32_t* applied_type, std::int32_t* quality) {
    if (!applied_type || !quality) return 0;
    if (static_cast<MsaaLevel>(level) == MsaaLevel::off) {
        *applied_type = 0;
        *quality = 0;
        return 1;
    }
    if (supported_type <= 1) return 0;
    *applied_type = (std::min)(RequestedMsaa(level), supported_type);
    *quality = 0;
    return 1;
}

std::int32_t PAL4_MOD_CALL VideoRect(std::int32_t mode, std::int32_t screen_width,
                                    std::int32_t screen_height, std::int32_t video_width,
                                    std::int32_t video_height, std::int32_t output[4]) {
    if (!output) return 0;
    AspectRatioRect rect{};
    switch (static_cast<BinkScalingMode>(mode)) {
    case BinkScalingMode::fit:
        rect = ComputeAspectFitRect(screen_width, screen_height, video_width, video_height);
        break;
    case BinkScalingMode::fill_width_crop:
        rect = ComputeAspectFillWidthRect(screen_width, screen_height, video_width, video_height);
        break;
    default:
        return 0;
    }
    if (!rect.valid) return 0;
    output[0] = rect.x;
    output[1] = rect.y;
    output[2] = rect.width;
    output[3] = rect.height;
    return 1;
}

}  // namespace

const Pal4GraphicsV1& LegacyGraphicsImplementation() noexcept {
    static const Pal4GraphicsV1 implementation{
        sizeof(Pal4GraphicsV1), &RequestedMsaa, &ChooseMsaa, &VideoRect};
    return implementation;
}

}  // namespace pal4::inject
