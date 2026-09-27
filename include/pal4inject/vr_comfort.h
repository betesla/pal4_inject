#pragma once
#include "pal4inject/vr_math.h"
#include <cstdint>

namespace pal4::inject {
// Render-only camera ownership. No game camera or script state is mutated.
class VrComfortCamera {
  public:
    const vrmath::RwMatrix &Select(const vrmath::RwMatrix &native, std::uintptr_t scene, bool story,
                                   std::uint64_t now_ms,
                                   const vrmath::RwMatrix* shot = nullptr);
    void Reset();
    bool Locked() const {
        return locked_;
    }

  private:
    vrmath::RwMatrix observer_{};
    std::uintptr_t scene_{};
    std::uint64_t release_at_{};
    bool valid_{}, locked_{};
};

// All panels are room-anchored. Mode transitions and explicit recenter choose
// a new anchor once; subsequent head poses must not move it.
class VrPanelAnchor {
  public:
    vrmath::Pose Place(const vrmath::Pose &head, int mode, float distance, bool recenter);
    void Reset() {
        valid_ = false;
    }

  private:
    vrmath::Pose anchor_{};
    int mode_{};
    bool valid_{};
};
} // namespace pal4::inject
