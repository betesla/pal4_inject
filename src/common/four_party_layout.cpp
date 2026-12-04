#include "../runtime/four_party_hud.h"

#include <algorithm>
#include <cmath>

namespace pal4::inject {

std::array<float, 4> BuildFourPartyStatusCardOffsets(float panel_width) noexcept {
    constexpr float kDefaultPanelWidth = 800.0F;
    if (!std::isfinite(panel_width) || panel_width <= 0.0F) {
        panel_width = kDefaultPanelWidth;
    }

    const float space_between_first_and_last = std::max(0.0F, panel_width - kFourPartyStatusCardWidth);
    const float preferred_step = panel_width >= 920.0F ? 228.0F : 198.0F;
    const float step = std::min(preferred_step, space_between_first_and_last / 3.0F);
    const float start = (space_between_first_and_last - 3.0F * step) * 0.5F;
    return {start, start + step, start + 2.0F * step, start + 3.0F * step};
}

}  // namespace pal4::inject
