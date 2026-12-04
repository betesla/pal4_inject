#pragma once

#include <array>

namespace pal4::inject {

inline constexpr float kFourPartyStatusCardWidth = 207.0F;
std::array<float, 4> BuildFourPartyStatusCardOffsets(float panel_width) noexcept;
bool FourPartyOwnsStatusCardLayout(const void* panel) noexcept;
}
