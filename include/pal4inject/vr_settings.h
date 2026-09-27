#pragma once
namespace pal4::inject {
struct VrSettings {
    bool enabled = false;
    float units_per_meter = 100.0F;
    float max_head_translation = 0.5F;
    float panel_distance = 2.0F;
    float panel_width = 2.4F;
};
} // namespace pal4::inject
