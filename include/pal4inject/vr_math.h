#pragma once

#include <cstdint>

namespace pal4::inject::vrmath {

// Column-vector rigid transform, matching OpenVR's HmdMatrix34_t layout.
struct Pose {
    float m[3][4]{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
};
struct Vec3 {
    float x{}, y{}, z{};
};
// RenderWare stores four padded vectors, not a conventional 4x4 matrix.
struct RwMatrix {
    Vec3 right{1, 0, 0};
    std::uint32_t flags{};
    Vec3 up{0, 1, 0};
    std::uint32_t pad1{};
    Vec3 at{0, 0, 1};
    std::uint32_t pad2{};
    Vec3 position{};
    std::uint32_t pad3{};
};
static_assert(sizeof(RwMatrix) == 64);
struct Projection {
    float m[4][4]{};
};

bool IsRigidPose(const Pose &pose) noexcept;
Pose Multiply(const Pose &a, const Pose &b) noexcept;
Pose Inverse(const Pose &pose) noexcept;
// Recenter only yaw and position: looking down while recentering must not tilt the world.
Pose RecenterOrigin(const Pose &head) noexcept;
Pose RelativeHead(const Pose &origin, const Pose &head, float max_translation) noexcept;
RwMatrix EyeCamera(const RwMatrix &base, const Pose &relative_head, const Pose &eye_to_head,
                   float units_per_meter) noexcept;
bool MakeProjection(float left, float right, float top, float bottom, float near_z, float far_z,
                    Projection *out) noexcept;

} // namespace pal4::inject::vrmath
