#include <pal4mods/official_vr.h>
#include "render_adapter.h"

#include "../../runtime/vr_session.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <new>
#include <string_view>

struct Pal4SteamVrSession {
    pal4::inject::VrSession backend;
};

namespace pal4::inject {
namespace {

void CopyText(std::string_view text, char* output, std::uint32_t capacity) noexcept {
    if (!output || !capacity) return;
    const auto count = (std::min)(text.size(), static_cast<std::size_t>(capacity - 1));
    if (count) std::memcpy(output, text.data(), count);
    output[count] = '\0';
}

template <typename Operation>
int32_t WithError(char* error, std::uint32_t capacity, Operation run) noexcept {
    try {
        std::string message;
        const bool success = run(&message);
        CopyText(message, error, capacity);
        return success;
    } catch (const std::exception& ex) {
        CopyText(ex.what(), error, capacity);
    } catch (...) {
        CopyText("SteamVR operation failed", error, capacity);
    }
    return 0;
}

Pal4SteamVrSession* PAL4_MOD_CALL Create() noexcept {
    return new (std::nothrow) Pal4SteamVrSession{};
}

void PAL4_MOD_CALL Release(Pal4SteamVrSession* session) noexcept {
    delete session;
}

int32_t PAL4_MOD_CALL Initialize(Pal4SteamVrSession* session, const wchar_t* api_path,
    Pal4SteamVrDeviceV1* device, char* error, std::uint32_t capacity) noexcept {
    return WithError(error, capacity, [&](std::string* message) {
        if (!session->backend.Initialize(api_path, message)) return false;
        device->diagnostic = session->backend.Diagnostic();
        device->adapter_index = session->backend.AdapterIndex();
        CopyText(session->backend.DeviceName(), device->name_utf8, sizeof(device->name_utf8));
        return true;
    });
}

int32_t PAL4_MOD_CALL WaitFrame(Pal4SteamVrSession* session, int32_t recenter,
    int32_t* quit_requested, char* error, std::uint32_t capacity) noexcept {
    return WithError(error, capacity, [&](std::string* message) {
        const bool ready = session->backend.WaitFrame(recenter != 0, message);
        *quit_requested = session->backend.QuitRequested();
        return ready;
    });
}

int32_t PAL4_MOD_CALL Submit(Pal4SteamVrSession* session, void* left, void* right,
    int32_t texture_type, char* error, std::uint32_t capacity) noexcept {
    if (texture_type != PAL4_STEAMVR_TEXTURE_D3D11 && texture_type != PAL4_STEAMVR_TEXTURE_D3D12) {
        CopyText("Unsupported SteamVR texture type", error, capacity);
        return 0;
    }
    const auto type = texture_type == PAL4_STEAMVR_TEXTURE_D3D12 ? vr::TextureType_DirectX12 : vr::TextureType_DirectX;
    return WithError(error, capacity, [&](std::string* message) {
        return session->backend.Submit(left, right, message, type);
    });
}

int32_t PAL4_MOD_CALL ShowPanel(Pal4SteamVrSession* session, void* texture, int32_t theater,
    int32_t story, float distance, float width, char* error, std::uint32_t capacity) noexcept {
    return WithError(error, capacity, [&](std::string* message) {
        const VrSettings panel{.panel_distance = distance, .panel_width = width};
        return session->backend.ShowPanel(texture, theater != 0, panel, message, story != 0);
    });
}

void PAL4_MOD_CALL HidePanel(Pal4SteamVrSession* session) noexcept { session->backend.HidePanel(); }

void PAL4_MOD_CALL ClearFrame(Pal4SteamVrSession* session) noexcept { session->backend.ClearFrame(); }

void PAL4_MOD_CALL RecommendedSize(const Pal4SteamVrSession* session, std::uint32_t* width,
    std::uint32_t* height) noexcept {
    session->backend.RecommendedSize(width, height);
}

int32_t PAL4_MOD_CALL InputAvailable(const Pal4SteamVrSession* session) noexcept {
    return session->backend.InputAvailable();
}

void PAL4_MOD_CALL FrameStats(const Pal4SteamVrSession* session, Pal4SteamVrFrameStatsV1* stats) noexcept {
    const auto timing = session->backend.Timing();
    *stats = {session->backend.DisplayFrequency(), timing.m_flClientFrameIntervalMs,
        timing.m_flTotalRenderGpuMs, timing.m_nReprojectionFlags,
        (timing.m_nReprojectionFlags & vr::VRCompositor_ReprojectionMotion) != 0, session->backend.InputAvailable()};
}

void PAL4_MOD_CALL RelativeHead(const Pal4SteamVrSession* session, float max_translation,
    Pal4SteamVrPoseV1* output) noexcept {
    const auto pose = session->backend.RelativeHead(max_translation);
    std::memcpy(output->m, pose.m, sizeof(pose.m));
}

void PAL4_MOD_CALL EyeToHead(const Pal4SteamVrSession* session, int32_t eye, Pal4SteamVrPoseV1* output) noexcept {
    const auto pose = session->backend.EyeToHead(eye);
    std::memcpy(output->m, pose.m, sizeof(pose.m));
}

void PAL4_MOD_CALL ProjectionRaw(const Pal4SteamVrSession* session, int32_t eye, float output[4]) noexcept {
    session->backend.ProjectionRaw(eye, output, output + 1, output + 2, output + 3);
}

} // namespace

const Pal4SteamVrV1& LegacySteamVrImplementation() noexcept {
    static const Pal4SteamVrV1 api{sizeof(Pal4SteamVrV1), Create, Release, Initialize,
        WaitFrame, Submit, ShowPanel, HidePanel, ClearFrame, RecommendedSize, InputAvailable,
        FrameStats, RelativeHead, EyeToHead, ProjectionRaw, &OfficialVrRenderAdapter()};
    return api;
}

} // namespace pal4::inject
