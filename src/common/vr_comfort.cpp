#include "pal4inject/vr_comfort.h"

namespace pal4::inject {
const vrmath::RwMatrix &VrComfortCamera::Select(const vrmath::RwMatrix &native,
                                                std::uintptr_t scene, bool story,
                                                std::uint64_t now_ms,
                                                const vrmath::RwMatrix* shot) {
    if (!valid_ || scene_ != scene) {
        observer_ = native;
        scene_ = scene;
        valid_ = true;
        locked_ = false;
        release_at_ = 0;
    }
    if (story) {
        locked_ = true;
        release_at_ = 0;
        if (shot) observer_ = *shot;
    } else if (locked_) {
        // Keep the same viewpoint between dialogue lines and while the native
        // camera finishes restoring its exploration pose.
        if (!release_at_)
            release_at_ = now_ms + 600;
        if (now_ms >= release_at_)
            locked_ = false;
    }
    if (!locked_)
        observer_ = native;
    return observer_;
}
void VrComfortCamera::Reset() {
    valid_ = locked_ = false;
    release_at_ = 0;
}
vrmath::Pose VrPanelAnchor::Place(const vrmath::Pose &head, int mode, float distance,
                                  bool recenter) {
    if (!valid_ || mode_ != mode || recenter) {
        anchor_ = vrmath::RecenterOrigin(head);
        mode_ = mode;
        valid_ = true;
    }
    vrmath::Pose offset{};
    offset.m[2][3] = -distance;
    return vrmath::Multiply(anchor_, offset);
}
} // namespace pal4::inject
