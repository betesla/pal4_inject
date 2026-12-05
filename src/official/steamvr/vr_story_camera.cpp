#include "vr_story_camera.h"
#include "pal4inject/ida_addresses.h"
#include "render_adapter.h"
#include "vr_runtime.h"
#include <cmath>
#include <cstring>

namespace pal4::inject {
namespace vr_engine {
extern const RenderHostV1* host;
bool StoryCutsEnabled();
void QueueStoryShot(void*, const vrmath::RwMatrix&);
}
namespace {
using InitFn = char(__thiscall *)(void *);
InitFn original_init{};
template <class T> T Read(const unsigned char *data, size_t offset) {
    T value{};
    std::memcpy(&value, data + offset, sizeof(value));
    return value;
}
char __fastcall HookInit(void *self, void *) {
    if (!original_init)
        return 0;
    const char result = original_init(self);
    if (!result || !vr_engine::StoryCutsEnabled())
        return result;
    vr_engine::host->hook_called(HookId::vr_camera_task_init);
    const auto *task = static_cast<unsigned char *>(self);
    const auto *camera = Read<unsigned char *>(task, 72);
    const auto *record = Read<unsigned char *>(task, 76);
    if (!camera || !record)
        return result;
    void *rw_camera = Read<void *>(camera, 0);
    if (!rw_camera)
        return result;
    vrmath::RwMatrix shot{};
    const auto mode = Read<int>(record, 56);
    if (mode == 1) {
        // Native immediate records have already applied all setters.
        const auto *frame = Read<unsigned char *>(static_cast<unsigned char *>(rw_camera), 4);
        if (!frame)
            return result;
        shot = Read<vrmath::RwMatrix>(frame, 16);
    } else if (mode == 0) {
        // 0x592F50 at t=1: pitch=start+delta, yaw=start+delta, roll unchanged.
        // Anchor!=0 interpolates look-at to record+12; otherwise eye to task+116.
        const float pitch = Read<float>(task, 92) + Read<float>(task, 140);
        const float yaw = Read<float>(task, 96) + Read<float>(task, 136);
        const float roll = Read<float>(task, 100);
        const float distance = Read<float>(record, 44);
        const bool look_at = Read<int>(task, 132) != 0;
        const auto anchor =
            look_at ? Read<vrmath::Vec3>(record, 12) : Read<vrmath::Vec3>(task, 116);
        if (!std::isfinite(pitch) || !std::isfinite(yaw) || !std::isfinite(roll) ||
            !std::isfinite(distance) || !std::isfinite(anchor.x) || !std::isfinite(anchor.y) ||
            !std::isfinite(anchor.z))
            return result;
        using RotateFn = void *(__cdecl *)(void *, const void *, float, int);
        const auto rotate = reinterpret_cast<RotateFn>(
            ida::ResolveRuntimeAddress(vr_engine::host->image_base, ida::kVrRwMatrixRotate));
        const vrmath::Vec3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
        shot.flags = 0x20003;
        rotate(&shot, &x, pitch, 0);
        rotate(&shot, &y, yaw, 2);
        rotate(&shot, &z, roll, 2);
        shot.position = anchor;
        if (look_at) {
            shot.position.x -= shot.at.x * distance;
            shot.position.y -= shot.at.y * distance;
            shot.position.z -= shot.at.z * distance;
        }
    } else {
        return result; // Unknown record kind: retain the current comfortable view.
    }
    vr_engine::QueueStoryShot(rw_camera, shot);
    return result; // Never modify the native elapsed/duration/complete fields.
}
} // namespace
void *VrStoryCameraReplacement() {
    return reinterpret_cast<void *>(&HookInit);
}
void SetVrStoryCameraOriginal(void *original) {
    original_init = reinterpret_cast<InitFn>(original);
}
} // namespace pal4::inject
