#pragma once

#include <cmath>

namespace pal4::inject {

// Convert a game angle in degrees to the range expected by PAL4's setters.
inline float NormalizeAngle360(const float angle_degrees) noexcept {
    float normalized = std::fmod(angle_degrees, 360.0F);
    if (normalized < 0.0F) {
        normalized += 360.0F;
    }
    if (normalized >= 360.0F) {
        normalized -= 360.0F;
    }
    return normalized;
}

}  // namespace pal4::inject
