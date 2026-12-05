#include <algorithm>
#include <cstdint>
#include <cstring>

#include "pal4mods/official_features.h"
#include "pal4mods/graphics_video.h"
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

std::int32_t PAL4_MOD_CALL RenderVideo(const Pal4VideoOperationsV1* ops,
    std::int32_t active, const std::int32_t rect[4]) {
    if (!ops || ops->struct_size < sizeof(*ops) || !ops->update || !ops->draw ||
        !ops->close || !ops->has_texture || !rect) return -1;
    if (!active) return PAL4_VIDEO_INACTIVE;
    if (ops->update(ops->context)) {
        ops->draw(ops->context, rect);
        return PAL4_VIDEO_DRAWN;
    }
    if (ops->has_texture(ops->context)) ops->close(ops->context);
    return PAL4_VIDEO_ENDED;
}

const Pal4ModHostV1* settings_host = nullptr;
std::int32_t PAL4_MOD_CALL Settings(std::int32_t* msaa, std::int32_t* scaling) {
    if (!msaa || !scaling || !settings_host || !settings_host->get_setting) return 0;
    *msaa = static_cast<int>(MsaaLevel::off);
    *scaling = static_cast<int>(BinkScalingMode::fit);
    char value[64]{};
    auto read = [&](const char* key) {
        const auto n = settings_host->get_setting(settings_host->context, key, value, sizeof(value));
        return n && n <= sizeof(value);
    };
    if (read("msaa_level")) {
        if (std::strcmp(value, "\"2x\"") == 0) *msaa = static_cast<int>(MsaaLevel::x2);
        else if (std::strcmp(value, "\"4x\"") == 0) *msaa = static_cast<int>(MsaaLevel::x4);
        else if (std::strcmp(value, "\"8x\"") == 0) *msaa = static_cast<int>(MsaaLevel::x8);
    }
    if (read("bink_scaling_mode") && std::strcmp(value, "\"fill_width_crop\"") == 0)
        *scaling = static_cast<int>(BinkScalingMode::fill_width_crop);
    return 1;
}
}  // namespace
void BindGraphicsSettingsHost(const Pal4ModHostV1* host) { settings_host = host; }

const Pal4GraphicsV1& LegacyGraphicsImplementation() noexcept {
    static const Pal4GraphicsVideoV1 implementation{
        {sizeof(Pal4GraphicsVideoV1), &RequestedMsaa, &ChooseMsaa, &VideoRect}, &RenderVideo, &Settings};
    return implementation.base;
}

}  // namespace pal4::inject
