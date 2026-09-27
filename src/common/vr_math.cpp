#include "pal4inject/vr_math.h"
#include <algorithm>
#include <cmath>

namespace pal4::inject::vrmath {
bool IsRigidPose(const Pose &p) noexcept {
    for (const auto &row : p.m)
        for (float x : row)
            if (!std::isfinite(x))
                return false;
    for (int a = 0; a < 3; ++a)
        for (int b = 0; b < 3; ++b) {
            float dot = 0;
            for (int k = 0; k < 3; ++k)
                dot += p.m[k][a] * p.m[k][b];
            if (std::fabs(dot - (a == b ? 1.0F : 0.0F)) > 0.02F)
                return false;
        }
    const float det = p.m[0][0] * (p.m[1][1] * p.m[2][2] - p.m[1][2] * p.m[2][1]) -
                      p.m[0][1] * (p.m[1][0] * p.m[2][2] - p.m[1][2] * p.m[2][0]) +
                      p.m[0][2] * (p.m[1][0] * p.m[2][1] - p.m[1][1] * p.m[2][0]);
    return det > 0.98F && det < 1.02F;
}
Pose Multiply(const Pose &a, const Pose &b) noexcept {
    Pose r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j) {
            r.m[i][j] = j == 3 ? a.m[i][3] : 0;
            for (int k = 0; k < 3; ++k)
                r.m[i][j] += a.m[i][k] * b.m[k][j];
        }
    return r;
}
Pose Inverse(const Pose &p) noexcept {
    Pose r{};
    for (int i = 0; i < 3; ++i) {
        r.m[i][3] = 0;
        for (int j = 0; j < 3; ++j) {
            r.m[i][j] = p.m[j][i];
            r.m[i][3] -= p.m[j][i] * p.m[j][3];
        }
    }
    return r;
}
Pose RecenterOrigin(const Pose &p) noexcept {
    Pose r{};
    const float yaw = std::atan2(p.m[0][2], p.m[2][2]);
    const float c = std::cos(yaw), s = std::sin(yaw);
    r.m[0][0] = c;
    r.m[0][2] = s;
    r.m[2][0] = -s;
    r.m[2][2] = c;
    for (int i = 0; i < 3; ++i)
        r.m[i][3] = p.m[i][3];
    return r;
}
Pose RelativeHead(const Pose &origin, const Pose &head, float max_translation) noexcept {
    Pose r = Multiply(Inverse(origin), head);
    float length = 0;
    for (int i = 0; i < 3; ++i)
        length += r.m[i][3] * r.m[i][3];
    length = std::sqrt(length);
    if (length > max_translation && length > 0)
        for (int i = 0; i < 3; ++i)
            r.m[i][3] *= std::max(0.0F, max_translation) / length;
    return r;
}
RwMatrix EyeCamera(const RwMatrix &b, const Pose &head, const Pose &eye, float units) noexcept {
    // RW D3D9 negates the camera right vector in its view matrix. OpenVR uses
    // right/up/back, so the neutral OpenVR basis in world space is -right/up/-at.
    Pose base{{{-b.right.x, b.up.x, -b.at.x, b.position.x},
               {-b.right.y, b.up.y, -b.at.y, b.position.y},
               {-b.right.z, b.up.z, -b.at.z, b.position.z}}};
    Pose local = Multiply(head, eye);
    for (int i = 0; i < 3; ++i)
        local.m[i][3] *= units;
    const Pose world = Multiply(base, local);
    RwMatrix r{};
    r.right = {-world.m[0][0], -world.m[1][0], -world.m[2][0]};
    r.up = {world.m[0][1], world.m[1][1], world.m[2][1]};
    r.at = {-world.m[0][2], -world.m[1][2], -world.m[2][2]};
    r.position = {world.m[0][3], world.m[1][3], world.m[2][3]};
    r.flags = 3; // orthonormal; translation and identity flags intentionally clear
    return r;
}
bool MakeProjection(float l, float r, float t, float b, float n, float f,
                    Projection *out) noexcept {
    if (!out || !std::isfinite(l) || !std::isfinite(r) || !std::isfinite(t) || !std::isfinite(b) ||
        !std::isfinite(n) || !std::isfinite(f) || r <= l || b <= t || n <= 0 || f <= n)
        return false;
    *out = {};
    out->m[0][0] = 2 / (r - l);
    out->m[1][1] = 2 / (b - t);
    out->m[2][0] = -(r + l) / (r - l);
    out->m[2][1] = (b + t) / (b - t);
    out->m[2][2] = f / (f - n);
    out->m[2][3] = 1;
    out->m[3][2] = -n * f / (f - n);
    return true;
}
} // namespace pal4::inject::vrmath
