#include "vr_session.h"
#include <cstring>

namespace pal4::inject {
namespace {
vrmath::Pose CopyPose(const vr::HmdMatrix34_t &m) {
    vrmath::Pose p{};
    static_assert(sizeof(p) == sizeof(m));
    std::memcpy(&p, &m, sizeof(p));
    return p;
}
bool Error(std::string *out, const std::string &message) {
    if (out)
        *out = message;
    return false;
}
} // namespace
VrSession::~VrSession() {
    Shutdown();
}
bool VrSession::Initialize(const std::filesystem::path &path, std::string *error) {
    if (Ready())
        return true;
    Shutdown();
#ifndef NDEBUG
    // Debug-only render harness. It never connects to or changes SteamVR, and
    // runtime status explicitly distinguishes it from headset validation.
    wchar_t diagnostic[4]{};
    if (GetEnvironmentVariableW(L"PAL4_VR_DIAGNOSTIC", diagnostic, 4) == 1 &&
        diagnostic[0] == L'1') {
        diagnostic_ = true;
        quit_ = false;
        device_name_ = "diagnostic synthetic pose (no headset)";
        return true;
    }
#endif
    // Only load the pinned x86 SDK beside our DLL, never a game-root DLL or PATH candidate.
    api_ = LoadLibraryExW(path.c_str(), nullptr,
                          LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!api_)
        return Error(error, "openvr_api.dll load failed (Win32 " + std::to_string(GetLastError()) +
                                "): " + path.string());
    const auto init = reinterpret_cast<uint32_t(__cdecl *)(vr::EVRInitError *,
                                                           vr::EVRApplicationType, const char *)>(
        GetProcAddress(api_, "VR_InitInternal2"));
    const auto get = reinterpret_cast<void *(__cdecl *)(const char *, vr::EVRInitError *)>(
        GetProcAddress(api_, "VR_GetGenericInterface"));
    const auto describe = reinterpret_cast<const char *(__cdecl *)(vr::EVRInitError)>(
        GetProcAddress(api_, "VR_GetVRInitErrorAsEnglishDescription"));
    const auto shutdown =
        reinterpret_cast<void(__cdecl *)()>(GetProcAddress(api_, "VR_ShutdownInternal"));
    if (!init || !get || !describe || !shutdown) {
        Shutdown();
        return Error(error, "OpenVR loader exports are missing");
    }
    vr::EVRInitError e = vr::VRInitError_None;
    init(&e, vr::VRApplication_Scene, nullptr);
    if (e != vr::VRInitError_None) {
        const std::string why = describe(e);
        Shutdown();
        return Error(error, "SteamVR initialization: " + why);
    }
    shutdown_ = shutdown;
    system_ = static_cast<vr::IVRSystem *>(get(vr::IVRSystem_Version, &e));
    compositor_ = static_cast<vr::IVRCompositor *>(get(vr::IVRCompositor_Version, &e));
    overlay_ = static_cast<vr::IVROverlay *>(get(vr::IVROverlay_Version, &e));
    if (!system_ || !compositor_ || !overlay_) {
        Shutdown();
        return Error(error, "SteamVR system/compositor/overlay interface is unavailable");
    }
    const std::string key = "pal4plus.vr.panel." + std::to_string(GetCurrentProcessId());
    const auto oe = overlay_->CreateOverlay(key.c_str(), "PAL4Plus", &panel_);
    if (oe != vr::VROverlayError_None) {
        Shutdown();
        return Error(error, "CreateOverlay failed: " + std::to_string(oe));
    }
    compositor_->SetTrackingSpace(vr::TrackingUniverseSeated);
    char model[256]{};
    system_->GetStringTrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd,
                                            vr::Prop_ModelNumber_String, model, sizeof(model));
    device_name_ = model;
    quit_ = false;
    return true;
}
void VrSession::Shutdown() {
    if (overlay_ && panel_ != vr::k_ulOverlayHandleInvalid)
        overlay_->DestroyOverlay(panel_);
    panel_ = vr::k_ulOverlayHandleInvalid;
    overlay_ = nullptr;
    compositor_ = nullptr;
    system_ = nullptr;
    if (shutdown_)
        shutdown_();
    shutdown_ = nullptr;
    if (api_)
        FreeLibrary(api_);
    api_ = nullptr;
    origin_valid_ = false;
    panel_anchor_.Reset();
    recenter_panel_ = true;
    diagnostic_ = false;
}
bool VrSession::WaitFrame(bool recenter, std::string *error) {
    if (!Ready())
        return Error(error, "SteamVR is not initialized");
    if (diagnostic_) {
        head_ = {};
        origin_ = {};
        origin_valid_ = true;
        return true;
    }
    vr::VREvent_t event{};
    while (system_->PollNextEvent(&event, sizeof(event))) {
        if (event.eventType == vr::VREvent_Quit || event.eventType == vr::VREvent_ProcessQuit) {
            system_->AcknowledgeQuit_Exiting();
            quit_ = true;
            return Error(error, "SteamVR requested application exit; returning to desktop mode");
        }
        if (event.eventType == vr::VREvent_SeatedZeroPoseReset)
            origin_valid_ = false;
    }
    vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount]{};
    const auto result = compositor_->WaitGetPoses(poses, vr::k_unMaxTrackedDeviceCount, nullptr, 0);
    const auto &p = poses[vr::k_unTrackedDeviceIndex_Hmd];
    const auto head = CopyPose(p.mDeviceToAbsoluteTracking);
    if (result != vr::VRCompositorError_None || !p.bDeviceIsConnected || !p.bPoseIsValid ||
        !vrmath::IsRigidPose(head)) {
        ClearFrame();
        return Error(error,
                     "headset tracking unavailable (compositor " + std::to_string(result) + ")");
    }
    head_ = head;
    if (recenter || !origin_valid_) {
        origin_ = vrmath::RecenterOrigin(head_);
        origin_valid_ = true;
        recenter_panel_ = true;
    }
    return true;
}
bool VrSession::Submit(void *left, void *right, std::string *error, vr::ETextureType type) {
    if (!Ready() || !left || !right)
        return Error(error, "stereo texture pair is incomplete");
    if (diagnostic_)
        return true;
    vr::Texture_t textures[2]{{left, type, vr::ColorSpace_Gamma},
                              {right, type, vr::ColorSpace_Gamma}};
    const auto l = compositor_->Submit(vr::Eye_Left, &textures[0]);
    const auto r = compositor_->Submit(vr::Eye_Right, &textures[1]);
    compositor_->PostPresentHandoff();
    if (l != vr::VRCompositorError_None || r != vr::VRCompositorError_None) {
        ClearFrame();
        return Error(error, "SteamVR Submit failed: left=" + std::to_string(l) +
                                " right=" + std::to_string(r));
    }
    return true;
}
bool VrSession::ShowPanel(void *texture, bool theater, const VrSettings &settings,
                          std::string *error, bool story) {
    if (diagnostic_)
        return texture != nullptr;
    if (!overlay_ || !texture)
        return Error(error, "VR panel texture unavailable");
    const auto panel = panel_anchor_.Place(head_, theater ? 2 : (story ? 1 : 0),
                                           settings.panel_distance, recenter_panel_);
    recenter_panel_ = false;
    auto e = overlay_->SetOverlayTransformAbsolute(
        panel_, vr::TrackingUniverseSeated, reinterpret_cast<const vr::HmdMatrix34_t *>(&panel));
    if (e == vr::VROverlayError_None)
        e = overlay_->SetOverlayWidthInMeters(panel_, settings.panel_width);
    if (e == vr::VROverlayError_None)
        e = overlay_->SetOverlayFlag(panel_, vr::VROverlayFlags_IsPremultiplied, !theater);
    vr::Texture_t t{texture, vr::TextureType_DirectX, vr::ColorSpace_Gamma};
    if (e == vr::VROverlayError_None)
        e = overlay_->SetOverlayTexture(panel_, &t);
    if (e == vr::VROverlayError_None)
        e = overlay_->ShowOverlay(panel_);
    if (e != vr::VROverlayError_None) {
        HidePanel();
        return Error(error, "VR overlay failed: " + std::to_string(e));
    }
    return true;
}
void VrSession::HidePanel() {
    if (overlay_ && panel_ != vr::k_ulOverlayHandleInvalid)
        overlay_->HideOverlay(panel_);
}
void VrSession::ClearFrame() {
    HidePanel();
    if (compositor_)
        compositor_->ClearLastSubmittedFrame();
}
vr::Compositor_FrameTiming VrSession::Timing() const {
    vr::Compositor_FrameTiming timing{};
    timing.m_nSize = sizeof(timing);
    if (compositor_)
        compositor_->GetFrameTiming(&timing, 1);
    return timing;
}
float VrSession::DisplayFrequency() const {
    return system_ ? system_->GetFloatTrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd,
                                                            vr::Prop_DisplayFrequency_Float)
                   : 0.0F;
}
int VrSession::AdapterIndex() const {
    int32_t index = diagnostic_ ? 0 : -1;
    if (system_)
        system_->GetDXGIOutputInfo(&index);
    return index;
}
void VrSession::RecommendedSize(uint32_t *width, uint32_t *height) const {
    *width = 1440;
    *height = 1600;
    if (system_)
        system_->GetRecommendedRenderTargetSize(width, height);
}
vrmath::Pose VrSession::RelativeHead(float limit) const {
    return vrmath::RelativeHead(origin_, head_, limit);
}
vrmath::Pose VrSession::EyeToHead(int eye) const {
    if (diagnostic_) {
        vrmath::Pose p{};
        p.m[0][3] = eye == 0 ? -0.032F : 0.032F;
        return p;
    }
    return CopyPose(system_->GetEyeToHeadTransform(static_cast<vr::EVREye>(eye)));
}
void VrSession::ProjectionRaw(int eye, float *l, float *r, float *t, float *b) const {
    if (diagnostic_) {
        *l = -1;
        *r = 1;
        *t = -0.8F;
        *b = 0.8F;
        return;
    }
    system_->GetProjectionRaw(static_cast<vr::EVREye>(eye), l, r, t, b);
}
} // namespace pal4::inject
