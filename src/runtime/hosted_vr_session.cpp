#include "hosted_vr_session.h"
#include "feature_providers.h"

#include <cstring>

namespace pal4::inject {
namespace {

bool SetResult(int32_t success, const char* message, std::string* error) {
    if (!success && error) *error = *message ? message : "SteamVR operation failed";
    return success != 0;
}

} // namespace

HostedVrSession::~HostedVrSession() { Shutdown(); }

bool HostedVrSession::Initialize(const std::filesystem::path& api_path, std::string* error) {
    if (Ready()) return true;
    const auto* provider = SteamVrProvider();
    if (!provider) return SetResult(0, "SteamVR MOD session provider is unavailable", error);
    const auto session = provider->create();
    if (!session) return SetResult(0, "SteamVR session allocation failed", error);
    char message[1024]{};
    Pal4SteamVrDeviceV1 device{};
    if (!provider->initialize(session, api_path.c_str(), &device, message, sizeof(message))) {
        provider->release(session);
        return SetResult(0, message, error);
    }
    api_ = provider;
    session_ = session;
    diagnostic_ = device.diagnostic != 0;
    quit_requested_ = false;
    adapter_index_ = device.adapter_index;
    device_name_ = device.name_utf8;
    return true;
}

void HostedVrSession::Shutdown() noexcept {
    if (session_) api_->release(session_);
    session_ = nullptr;
    api_ = nullptr;
    adapter_index_ = -1;
    diagnostic_ = false;
}

bool HostedVrSession::WaitFrame(bool recenter, std::string* error) {
    if (!Ready()) return SetResult(0, "SteamVR is not initialized", error);
    char message[1024]{};
    int32_t quit = 0;
    const auto result = api_->wait_frame(session_, recenter, &quit, message, sizeof(message));
    quit_requested_ = quit != 0;
    return SetResult(result, message, error);
}

bool HostedVrSession::Submit(void* left, void* right, std::string* error, Pal4SteamVrTextureType type) {
    if (!Ready()) return SetResult(0, "SteamVR is not initialized", error);
    char message[1024]{};
    return SetResult(api_->submit(session_, left, right, type, message, sizeof(message)), message, error);
}

bool HostedVrSession::ShowPanel(void* texture, bool theater, const VrSettings& settings,
    std::string* error, bool story) {
    if (!Ready()) return SetResult(0, "SteamVR is not initialized", error);
    char message[1024]{};
    const auto result = api_->show_panel(session_, texture, theater, story, settings.panel_distance,
        settings.panel_width, message, sizeof(message));
    return SetResult(result, message, error);
}

void HostedVrSession::RecommendedSize(std::uint32_t* width, std::uint32_t* height) const {
    *width = 1440;
    *height = 1600;
    if (Ready()) api_->recommended_size(session_, width, height);
}

void HostedVrSession::HidePanel() { if (Ready()) api_->hide_panel(session_); }

void HostedVrSession::ClearFrame() { if (Ready()) api_->clear_frame(session_); }

bool HostedVrSession::InputAvailable() const { return Ready() && api_->input_available(session_) != 0; }

Pal4SteamVrFrameStatsV1 HostedVrSession::FrameStats() const {
    Pal4SteamVrFrameStatsV1 stats{};
    if (Ready()) api_->frame_stats(session_, &stats);
    return stats;
}

vrmath::Pose HostedVrSession::RelativeHead(float max_translation) const {
    vrmath::Pose pose;
    if (Ready()) {
        Pal4SteamVrPoseV1 value{};
        api_->relative_head(session_, max_translation, &value);
        std::memcpy(pose.m, value.m, sizeof(pose.m));
    }
    return pose;
}

vrmath::Pose HostedVrSession::EyeToHead(int eye) const {
    vrmath::Pose pose;
    if (Ready()) {
        Pal4SteamVrPoseV1 value{};
        api_->eye_to_head(session_, eye, &value);
        std::memcpy(pose.m, value.m, sizeof(pose.m));
    }
    return pose;
}

void HostedVrSession::ProjectionRaw(int eye, float* left, float* right, float* top, float* bottom) const {
    float bounds[4]{};
    if (Ready()) api_->projection_raw(session_, eye, bounds);
    *left = bounds[0];
    *right = bounds[1];
    *top = bounds[2];
    *bottom = bounds[3];
}

} // namespace pal4::inject
