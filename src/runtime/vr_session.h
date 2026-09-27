#pragma once
#include "pal4inject/vr_comfort.h"
#include "pal4inject/vr_math.h"
#include "pal4inject/vr_settings.h"
#include <filesystem>
#include <openvr.h>
#include <string>
#include <windows.h>

namespace pal4::inject {
class VrSession {
  public:
    ~VrSession();
    bool Initialize(const std::filesystem::path &api_path, std::string *error);
    void Shutdown();
    bool WaitFrame(bool recenter, std::string *error);
    bool Submit(void *left, void *right, std::string *error,
                vr::ETextureType type = vr::TextureType_DirectX);
    bool ShowPanel(void *texture, bool theater, const VrSettings &settings, std::string *error,
                   bool story = false);
    void RecommendedSize(uint32_t *width, uint32_t *height) const;
    void HidePanel();
    void ClearFrame();
    bool Ready() const {
        return diagnostic_ || compositor_ != nullptr;
    }
    bool Diagnostic() const {
        return diagnostic_;
    }
    bool QuitRequested() const {
        return quit_;
    }
    bool InputAvailable() const {
        return diagnostic_ || (system_ && system_->IsInputAvailable() && overlay_ &&
                               !overlay_->IsDashboardVisible());
    }
    int AdapterIndex() const;
    vr::Compositor_FrameTiming Timing() const;
    float DisplayFrequency() const;
    vrmath::Pose RelativeHead(float max_translation) const;
    vrmath::Pose EyeToHead(int eye) const;
    void ProjectionRaw(int eye, float *l, float *r, float *t, float *b) const;
    const std::string &DeviceName() const {
        return device_name_;
    }

  private:
    HMODULE api_{};
    void(__cdecl *shutdown_)(){};
    vr::IVRSystem *system_{};
    vr::IVRCompositor *compositor_{};
    vr::IVROverlay *overlay_{};
    vr::VROverlayHandle_t panel_ = vr::k_ulOverlayHandleInvalid;
    vrmath::Pose head_{}, origin_{};
    VrPanelAnchor panel_anchor_;
    bool recenter_panel_{true};
    bool origin_valid_{}, quit_{}, diagnostic_{};
    std::string device_name_;
};
} // namespace pal4::inject
