#pragma once
namespace pal4::inject {
struct VrSettings {
    bool enabled = false;
    float units_per_meter = 50.0F;
    float max_head_translation = 0.5F;
    float panel_distance = 2.0F;
    float panel_width = 2.4F;
    float render_scale = 1.0F;
    int msaa_samples = 4;
    int anisotropy = 16;
    bool lock_story_camera = true;
    bool snap_story_camera = true;
    bool gpu_transfer = true;
};
} // namespace pal4::inject
