#pragma once

#include <pal4inject/vr_math.h>
#include <pal4inject/vr_settings.h>
#include <pal4mods/official_vr.h>

#include <filesystem>
#include <string>

namespace pal4::inject {

class HostedVrSession {
public:
    HostedVrSession() = default;
    ~HostedVrSession();
    HostedVrSession(const HostedVrSession&) = delete;
    HostedVrSession& operator=(const HostedVrSession&) = delete;

    bool Initialize(const std::filesystem::path& api_path, std::string* error);
    void Shutdown() noexcept;
    bool WaitFrame(bool recenter, std::string* error);
    bool Submit(void* left, void* right, std::string* error,
        Pal4SteamVrTextureType type = PAL4_STEAMVR_TEXTURE_D3D11);
    bool ShowPanel(void* texture, bool theater, const VrSettings& settings, std::string* error,
        bool story = false);
    void RecommendedSize(std::uint32_t* width, std::uint32_t* height) const;
    void HidePanel();
    void ClearFrame();

    bool Ready() const { return session_ != nullptr; }
    bool Diagnostic() const { return diagnostic_; }
    bool QuitRequested() const { return quit_requested_; }
    bool InputAvailable() const;
    int AdapterIndex() const { return adapter_index_; }
    Pal4SteamVrFrameStatsV1 FrameStats() const;
    vrmath::Pose RelativeHead(float max_translation) const;
    vrmath::Pose EyeToHead(int eye) const;
    void ProjectionRaw(int eye, float* left, float* right, float* top, float* bottom) const;
    const std::string& DeviceName() const { return device_name_; }

private:
    const Pal4SteamVrV1* api_ = nullptr;
    Pal4SteamVrSession* session_ = nullptr;
    int adapter_index_ = -1;
    bool diagnostic_ = false;
    bool quit_requested_ = false;
    std::string device_name_;
};

} // namespace pal4::inject
