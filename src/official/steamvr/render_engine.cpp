#include "render_adapter.h"
#include <algorithm>
#include <map>
#include <nlohmann/json.hpp>
#include "pal4inject/vr_math.h"
#include "pal4mods/host.h"
#include "../../launcher/update_manifest.h"
#include "hosted_vr_session.h"
#include "pal4inject/ida_addresses.h"
#include "pal4inject/runtime_paths.h"
#include "pal4inject/vr_comfort.h"
#include "vr_eye_target.h"
#include "vr_frame_pacing.h"
#include "vr_gpu_bridge.h"
#include "vr_input.h"
#include "vr_story_camera.h"
#include "vr_texture_bridge.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <sstream>

namespace pal4::inject::vr_engine {
const RenderHostV1* host = nullptr;
const Pal4ModHostV1* mod_host = nullptr;

template<typename T> T Setting(const char* name, T fallback) {
    char text[64]{};
    const auto count = mod_host->get_setting(mod_host->context, name, text, sizeof(text));
    if (!count || count > sizeof(text)) return fallback;
    try { return nlohmann::json::parse(text).get<T>(); }
    catch (const nlohmann::json::exception&) { return fallback; }
}
void Log(const std::string& message) { host->log(message.c_str()); }
void* GetVrReplacementForHook(HookId);
namespace {
using Microsoft::WRL::ComPtr;
using WorldDrawFn = void(__thiscall *)(void *, void *);
using UiDrawFn = void *(__thiscall *)(void *, void *);
using ShowRasterFn = int(__cdecl *)(void *);
using ShutdownFn = LONG(__cdecl *)();
using MinimapDrawFn = char(__thiscall *)(void *, void *);
using SamplerStateFn = int(__cdecl *)(int, int, int);
WorldDrawFn original_world{};
UiDrawFn original_ui{};
ShowRasterFn original_show{};
ShutdownFn original_shutdown{};
MinimapDrawFn original_minimap{};
UiDrawFn original_effect{};
SamplerStateFn original_sampler{};
using DeviceReleaseFn = int(__cdecl *)();
DeviceReleaseFn original_device_release{};

struct Runtime {
    VrSettings settings{};
    HostedVrSession session;
    VrTextureBridge bridge;
    VrEyeTarget eye_target;
    VrGpuBridge gpu_bridge;
    bool gpu_attempted{}, gpu_active{}, gpu_frame{};
    std::string gpu_error;
    ComPtr<IDirect3DTexture9> hud_texture;
    ComPtr<IDirect3DSurface9> hud_surface;
    bool frame_started{}, tracking{}, stereo{}, hud{}, rendering{}, force_theater{}, stopped{};
    bool pending_recenter{}, submitted{};
    bool ui_visible{true};
    void *minimap_self{}, *minimap_camera{}, *effect_self{}, *effect_camera{};
    bool initialization_attempted{};
    uint64_t frames{}, stereo_frames{};
    double transfer_ms{};
    std::string last_error;
    VrComfortCamera comfort;
    bool eye_rendering{}, story_locked{};
    uint32_t eye_width{}, eye_height{};
    int eye_samples{}, applied_anisotropy{1};
    bool anisotropic_supported{};
    vrmath::RwMatrix pending_shot{};
    void *shot_camera{};
    uint64_t story_cuts{}, device_resets{};
    bool desktop_mirrored{};
    double readback_ms{}, upload_ms{}, world_ms{}, desktop_ms{}, frame_work_ms{};
    std::chrono::steady_clock::time_point work_start;
};
// Explicit shutdown runs on the game's render thread, never inside DllMain.
Runtime &State() {
    static auto *state = new Runtime;
    return *state;
}
std::mutex status_mutex;
std::map<std::string, std::string> status{
    {"vr_requested", "0"}, {"vr_active", "0"}, {"vr_mode", "off"}};

template <class T> T Resolve(uint32_t ea) {
    return reinterpret_cast<T>(ida::ResolveRuntimeAddress(host->image_base, ea));
}
IDirect3DDevice9 *Device() {
    const auto device = Resolve<IDirect3DDevice9 **>(ida::kVrD3d9DeviceGlobal);
    return device ? *device : nullptr;
}
void Publish(const char *mode) {
    auto &s = State();
    std::lock_guard lock(status_mutex);
    const auto frame = s.session.FrameStats();
    status = {{"vr_requested", s.settings.enabled ? "1" : "0"},
              {"vr_frame_pacing", VrFramePacingActive() ? "steamvr" : "native"},
              {"vr_display_hz", std::to_string(frame.display_frequency)},
              {"vr_compositor_interval_ms", std::to_string(frame.compositor_interval_ms)},
              {"vr_compositor_gpu_ms", std::to_string(frame.compositor_gpu_ms)},
              {"vr_reprojection_flags", std::to_string(frame.reprojection_flags)},
              {"vr_motion_smoothing", frame.motion_smoothing ? "1" : "0"},
              {"vr_active", s.submitted && !s.session.Diagnostic() ? "1" : "0"},
              {"vr_force_theater", s.force_theater ? "1" : "0"},
              {"vr_input_available", frame.input_available ? "1" : "0"},
              {"vr_diagnostic", s.session.Diagnostic() ? "1" : "0"},
              {"vr_mode", mode},
              {"vr_headset", s.session.DeviceName()},
              {"vr_frames", std::to_string(s.frames)},
              {"vr_stereo_frames", std::to_string(s.stereo_frames)},
              {"vr_transfer_ms", std::to_string(s.transfer_ms)},
              {"vr_readback_ms", std::to_string(s.readback_ms)},
              {"vr_upload_ms", std::to_string(s.upload_ms)},
              {"vr_world_cpu_ms", std::to_string(s.world_ms)},
              {"vr_desktop_cpu_ms", std::to_string(s.desktop_ms)},
              {"vr_frame_work_ms", std::to_string(s.frame_work_ms)},
              {"vr_desktop_mirrored", s.desktop_mirrored ? "1" : "0"},
              {"vr_buffer_allocations", std::to_string(s.bridge.Allocations())},
              {"vr_device_resets", std::to_string(s.device_resets)},
              {"vr_story_cuts", std::to_string(s.story_cuts)},
              {"vr_story_camera", !s.settings.lock_story_camera
                                      ? "native"
                                      : (s.settings.snap_story_camera ? "snap" : "fixed")},
              {"vr_eye_width", std::to_string(s.eye_width)},
              {"vr_eye_height", std::to_string(s.eye_height)},
              {"vr_msaa_applied", std::to_string(s.eye_samples)},
              {"vr_anisotropy_applied", std::to_string(s.applied_anisotropy)},
              {"vr_story_locked", s.story_locked ? "1" : "0"},
              {"vr_ui_anchor", "room"},
              {"vr_ui_visible", s.ui_visible ? "1" : "0"},
              {"vr_world_scale", std::to_string(100.0F / s.settings.units_per_meter)},
              {"vr_transfer_path", s.gpu_frame ? "d3d9on12_gpu" : "d3d9_readback_d3d11"},
              {"vr_gpu_error", s.gpu_error},
              {"vr_error", s.last_error}};
}
void Report(const std::string &message) {
    auto &s = State();
    s.submitted = false;
    SetVrFramePacingActive(false);
    if (message != s.last_error) {
        Log("vr_error=" + message);
        s.last_error = message;
    }
    Publish("unavailable");
}
std::filesystem::path ApiPath() {
    HMODULE module{};
    wchar_t path[32768]{};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&ApiPath), &module);
    const DWORD n = GetModuleFileNameW(module, path, 32768);
    if (!n || n >= std::size(path)) return {};
    const auto api = std::filesystem::path(std::wstring(path, n)).parent_path() / L"openvr_api.dll";
    if (host->hosted) {
        try {
            if (update::Sha256(api) != "6fed734924b4b38faa6417a6c711e3a78d1b162b1fd3042b7d9908ec8d41d2b5") return {};
        } catch (...) { return {}; }
    }
    return api;
}
bool HooksAvailable() {
    constexpr HookId required[] = {HookId::vr_world_draw, HookId::vr_ui_draw, HookId::vr_show_raster,
        HookId::vr_shutdown, HookId::vr_minimap_draw, HookId::vr_screen_effect_draw,
        HookId::vr_sampler_state, HookId::vr_camera_task_init, HookId::vr_device_release};
    return std::all_of(std::begin(required), std::end(required), host->hook_active);
}
bool BeginFrame() {
    auto &s = State();
    if (!s.settings.enabled || s.stopped)
        return false;
    if (s.frame_started)
        return s.tracking;
    s.frame_started = true;
    s.stereo = false;
    s.gpu_frame = false;
    s.hud = false;
    s.tracking = false;
    s.transfer_ms = 0;
    s.readback_ms = s.upload_ms = s.world_ms = s.desktop_ms = 0;
    s.desktop_mirrored = false;
    if (!HooksAvailable()) {
        s.session.ClearFrame();
        Report("VR hooks are incomplete or disabled; desktop rendering retained");
        return false;
    }
    if (!s.session.Ready()) {
        if (s.initialization_attempted)
            return false;
        s.initialization_attempted = true;
        std::string error;
        if (!s.session.Initialize(ApiPath(), &error)) {
            Report(error);
            return false;
        }
        if (!s.bridge.Initialize(s.session.AdapterIndex(), &error)) {
            s.session.Shutdown();
            Report(error);
            return false;
        }
        Log("vr_initialized device=" + s.session.DeviceName() +
                                         " transfer=d3d9_readback_d3d11");
    }
    std::string error;
    if (!s.session.WaitFrame(s.pending_recenter, &error)) {
        if (s.session.QuitRequested()) {
            s.session.Shutdown();
            s.gpu_bridge.Shutdown();
            s.bridge.Shutdown();
            s.stopped = true;
        }
        Report(error);
        return false;
    }
    s.pending_recenter = false;
    s.tracking = true;
    SetVrFramePacingActive(!s.session.Diagnostic());
    s.work_start = std::chrono::steady_clock::now();
    return true;
}
bool IsExploration() {
    // Game_State_GetEntryById and Game_InitializeStateAndUI prove vtable +20
    // returns the PALIV token. Read/call this only on the game render thread.
    const auto entry = host->game_state();
    if (!entry)
        return false;
    const auto table = *reinterpret_cast<std::uintptr_t **>(entry);
    const auto id = reinterpret_cast<int(__thiscall *)(void *)>(table[5]);
    if (id(reinterpret_cast<void *>(entry)) != 1)
        return false;
    // BinkPlayer_UpdateAndRender reads the enabled byte and the player+4
    // handle. A movie inside PALIV_SCENE must use the theater as well.
    auto *player = *Resolve<unsigned char **>(ida::kVrBinkPlayerGlobal);
    return !player || !*player ||
           !Resolve<bool(__thiscall *)(void *)>(ida::kVrBinkIsPlaying)(player + 4);
}
bool StoryOwnsCamera() {
    // giPlayerLock/UnLock -> PalActorControl_ResetAndSync @ 0x423AC0 writes
    // actor-control[0]. Read it, do not invoke a singleton constructor.
    auto *control = *Resolve<uint32_t **>(ida::kVrActorControlGlobal);
    if (control && control[0] == 0)
        return true;
    // Camera_GetActiveCameraObject returns manager[12]. The object's task
    // container starts at +16: count +24 and complete byte +28. This covers
    // camera sequences that do not explicitly lock the player.
    auto *manager = *Resolve<void ***>(ida::kVrCameraManagerGlobal);
    auto *object = manager ? static_cast<unsigned char *>(manager[12]) : nullptr;
    if (object && *reinterpret_cast<uint32_t *>(object + 24) && !object[28])
        return true;
    auto *ui = Resolve<void **(__cdecl *)()>(ida::kUiFrameManagerGetInstance)();
    void *dialog = ui ? ui[109] : nullptr; // CreateScenarioDialog cached slot.
    return dialog && static_cast<void **>(dialog)[9] &&
           Resolve<bool(__thiscall *)(void *)>(ida::kVrDialogIsVisible)(dialog);
}
int __cdecl HookSamplerState(int stage, int state, int value) {
    auto &s = State();
    if (!original_sampler)
        return 0;
    if (s.eye_rendering && stage >= 0 && stage < 8) {
        if (state == D3DSAMP_MINFILTER)
            value = s.anisotropic_supported && s.applied_anisotropy > 1 ? D3DTEXF_ANISOTROPIC
                                                                        : D3DTEXF_LINEAR;
        else if (state == D3DSAMP_MAGFILTER || state == D3DSAMP_MIPFILTER)
            value = D3DTEXF_LINEAR;
        else if (state == D3DSAMP_MAXANISOTROPY)
            value = s.applied_anisotropy;
        host->hook_called(HookId::vr_sampler_state);
    }
    return original_sampler(stage, state, value);
}
void EndDeviceScene(IDirect3DDevice9 *d) {
    auto *active = Resolve<int *>(ida::kVrD3d9SceneActiveGlobal);
    if (*active) {
        d->EndScene();
        *active = 0;
    }
}
bool StartDeviceScene(IDirect3DDevice9 *d) {
    auto *active = Resolve<int *>(ida::kVrD3d9SceneActiveGlobal);
    if (*active)
        return true;
    if (FAILED(d->BeginScene()))
        return false;
    *active = 1;
    return true;
}
using CameraFn = void *(__cdecl *)(void *);
void EndCamera(void *camera) {
    Resolve<CameraFn>(ida::kVrRwCameraEndUpdate)(camera);
}
bool BeginCamera(void *camera) {
    return Resolve<CameraFn>(ida::kRwCameraBeginUpdate)(camera) != nullptr;
}
void SetFrame(void *frame, const vrmath::RwMatrix &matrix) {
    Resolve<void *(__cdecl *)(void *, const void *, int)>(ida::kVrRwFrameTransform)(frame, &matrix,
                                                                                    0);
    Resolve<void *(__cdecl *)(void *)>(ida::kVrRwFrameUpdateObjects)(frame);
}
void SetWindow(void *camera, const float *window) {
    Resolve<void *(__cdecl *)(void *, const float *)>(ida::kVrRwCameraSetViewWindow)(camera,
                                                                                     window);
}
void ClearCamera(void *camera) {
    Resolve<void *(__cdecl *)(void *, const void *, int)>(ida::kVrRwCameraClear)(
        camera, Resolve<const void *>(ida::kVrFrameClearColor), 3);
}
void BaselineRenderStates() {
    auto *render_interface = *Resolve<std::uintptr_t **>(ida::kRenderStateInterfaceGlobal);
    auto set = reinterpret_cast<void(__cdecl *)(int, int)>(render_interface[8]);
    set(20, 2);
    set(6, 1);
    set(8, 1);
}
bool Capture(IDirect3DDevice9 *d, IDirect3DSurface9 *source, VrTextureBridge::Slot slot,
             bool opaque) {
    std::string error;
    auto &s = State();
    if (!s.bridge.Capture(d, source, slot, opaque, &error)) {
        Report(error);
        return false;
    }
    s.transfer_ms += s.bridge.LastTransferMs();
    s.readback_ms += s.bridge.LastReadbackMs();
    s.upload_ms += s.bridge.LastUploadMs();
    return true;
}

void __fastcall HookWorldDraw(void *self, void *, void *argument_camera) {
    auto &s = State();
    host->hook_called(HookId::vr_world_draw);
    if (!original_world)
        return;
    if (s.rendering || !BeginFrame()) {
        original_world(self, argument_camera);
        return;
    }
    const bool exploration = IsExploration();
    if (!exploration) {
        s.comfort.Reset();
        s.story_locked = false;
    }
    if (s.force_theater || !exploration || s.stereo) {
        original_world(self, argument_camera);
        return;
    }
    auto *d = Device();
    auto *render_interface = *Resolve<void ***>(ida::kRenderStateInterfaceGlobal);
    void *camera = render_interface ? render_interface[0] : nullptr;
    if (!d || !camera) {
        original_world(self, argument_camera);
        return;
    }
    auto *bytes = static_cast<unsigned char *>(camera);
    void *frame = *reinterpret_cast<void **>(bytes + 4);
    if (!frame) {
        original_world(self, argument_camera);
        return;
    }
    vrmath::RwMatrix base{};
    std::memcpy(&base, static_cast<unsigned char *>(frame) + 16, sizeof(base));
    const bool cut =
        s.settings.lock_story_camera && s.settings.snap_story_camera && s.shot_camera == camera;
    const auto observer =
        s.comfort.Select(base, reinterpret_cast<std::uintptr_t>(static_cast<void **>(self)[4]),
                         s.settings.lock_story_camera && (cut || StoryOwnsCamera()),
                         GetTickCount64(), cut ? &s.pending_shot : nullptr);
    if (cut)
        ++s.story_cuts;
    s.shot_camera = nullptr;
    s.story_locked = s.comfort.Locked();
    float saved_window[2]{}, saved_offset[2]{};
    std::memcpy(saved_window, bytes + 104, sizeof(saved_window));
    std::memcpy(saved_offset, bytes + 120, sizeof(saved_offset));
    const float near_z = *reinterpret_cast<float *>(bytes + 128),
                far_z = *reinterpret_cast<float *>(bytes + 132);
    const auto head = s.session.RelativeHead(s.settings.max_head_translation);
    ComPtr<IDirect3DSurface9> target, depth;
    D3DVIEWPORT9 desktop_viewport{};
    if (FAILED(d->GetRenderTarget(0, &target)) || FAILED(d->GetViewport(&desktop_viewport))) {
        original_world(self, argument_camera);
        return;
    }
    d->GetDepthStencilSurface(&depth);
    uint32_t recommended_width{}, recommended_height{};
    s.session.RecommendedSize(&recommended_width, &recommended_height);
    auto &eye_target = s.eye_target;
    std::string target_error;
    if (!eye_target.Create(d, recommended_width, recommended_height, s.settings.render_scale,
                           s.settings.msaa_samples, &target_error)) {
        Report(target_error);
        original_world(self, argument_camera);
        return;
    }
    s.eye_width = eye_target.Size().width;
    s.eye_height = eye_target.Size().height;
    s.eye_samples = eye_target.Samples();
    D3DCAPS9 caps{};
    d->GetDeviceCaps(&caps);
    s.anisotropic_supported = (caps.TextureFilterCaps & D3DPTFILTERCAPS_MINFANISOTROPIC) != 0;
    s.applied_anisotropy =
        s.anisotropic_supported
            ? std::max(1, std::min(s.settings.anisotropy, static_cast<int>(caps.MaxAnisotropy)))
            : 1;
    constexpr D3DSAMPLERSTATETYPE sampler_states[]{D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER,
                                                   D3DSAMP_MIPFILTER, D3DSAMP_MAXANISOTROPY};
    DWORD saved_samplers[8][4]{}, saved_antialias{};
    for (int stage = 0; stage < 8; ++stage)
        for (int i = 0; i < 4; ++i)
            d->GetSamplerState(stage, sampler_states[i], &saved_samplers[stage][i]);
    d->GetRenderState(D3DRS_MULTISAMPLEANTIALIAS, &saved_antialias);
    s.rendering = true;
    EndCamera(camera);
    EndDeviceScene(d);
    if (s.settings.gpu_transfer && !s.session.Diagnostic() && !s.gpu_attempted) {
        s.gpu_attempted = true;
        s.gpu_active = s.gpu_bridge.Initialize(d, &s.gpu_error);
        Log(s.gpu_active ? "vr_gpu_bridge ready"
                                                      : "vr_gpu_fallback=" + s.gpu_error);
    }
    s.gpu_frame = s.gpu_active;
    bool good = true;
    for (int eye = 0; eye < 2 && good; ++eye) {
        float l{}, r{}, t{}, b{};
        s.session.ProjectionRaw(eye, &l, &r, &t, &b);
        vrmath::Projection projection{};
        const auto eye_pose = s.session.EyeToHead(eye);
        if (!vrmath::IsRigidPose(eye_pose) ||
            !vrmath::MakeProjection(l, r, t, b, near_z, far_z, &projection)) {
            Report("invalid eye pose or projection");
            good = false;
            break;
        }
        const auto matrix = vrmath::EyeCamera(observer, head, eye_pose, s.settings.units_per_meter);
        SetFrame(frame, matrix);
        // A symmetric enclosing frustum avoids asymmetric-eye edge culling.
        // D3D's actual off-axis projection is applied after RW BeginUpdate.
        const float window[]{std::max(std::fabs(l), std::fabs(r)),
                             std::max(std::fabs(t), std::fabs(b))};
        const float offset[2]{};
        SetWindow(camera, window);
        Resolve<void *(__cdecl *)(void *, const float *)>(ida::kVrRwCameraSetViewOffset)(camera,
                                                                                         offset);
        ClearCamera(camera);
        if (!BeginCamera(camera)) {
            Report("eye camera BeginUpdate failed");
            good = false;
            break;
        }
        const auto *color = Resolve<unsigned char *>(ida::kVrFrameClearColor);
        if (!eye_target.BindAndClear(d, D3DCOLOR_ARGB(color[3], color[0], color[1], color[2]))) {
            EndCamera(camera);
            EndDeviceScene(d);
            Report("VR eye target bind failed");
            good = false;
            break;
        }
        Resolve<int(__cdecl *)(int, const void *)>(ida::kVrRwD3d9SetTransform)(D3DTS_PROJECTION,
                                                                               &projection);
        BaselineRenderStates();
        s.eye_rendering = true;
        for (int stage = 0; stage < 8; ++stage)
            for (int i = 0; i < 4; ++i)
                HookSamplerState(stage, sampler_states[i], saved_samplers[stage][i]);
        d->SetRenderState(D3DRS_MULTISAMPLEANTIALIAS, TRUE);
        const auto draw_start = std::chrono::steady_clock::now();
        original_world(self, argument_camera);
        s.world_ms +=
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - draw_start)
                .count();
        s.eye_rendering = false;
        EndCamera(camera);
        EndDeviceScene(d);
        if (s.gpu_frame) {
            const auto start = std::chrono::steady_clock::now();
            good = s.gpu_bridge.Capture(d, eye_target.Surface(), eye, &s.gpu_error);
            s.transfer_ms +=
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
                    .count();
            if (!good) {
                s.gpu_active = false; // Use the compatibility bridge next frame.
                Report(s.gpu_error);
            }
        } else {
            good = Capture(d, eye_target.Surface(),
                           eye == 0 ? VrTextureBridge::left : VrTextureBridge::right, false);
        }
    }
    d->SetDepthStencilSurface(nullptr);
    d->SetRenderTarget(0, target.Get());
    d->SetDepthStencilSurface(depth.Get());
    d->SetViewport(&desktop_viewport);
    for (int stage = 0; stage < 8; ++stage)
        for (int i = 0; i < 4; ++i)
            original_sampler(stage, sampler_states[i], saved_samplers[stage][i]);
    d->SetRenderState(D3DRS_MULTISAMPLEANTIALIAS, saved_antialias);
    // Restore all game-owned camera state before the desktop pass and before
    // scripts/input run again. Head pose never becomes a gameplay camera angle.
    SetFrame(frame, base);
    SetWindow(camera, saved_window);
    Resolve<void *(__cdecl *)(void *, const float *)>(ida::kVrRwCameraSetViewOffset)(camera,
                                                                                     saved_offset);
    ClearCamera(camera);
    EndDeviceScene(d);
    s.desktop_mirrored =
        good &&
        s.bridge.Mirror(d, s.gpu_frame ? s.gpu_bridge.MirrorSurface() : eye_target.Surface(),
                        target.Get());
    const bool restored = BeginCamera(camera);
    if (!restored) {
        Report("desktop camera restore BeginUpdate failed");
        good = false;
    } else {
        BaselineRenderStates();
        if (!s.desktop_mirrored) {
            const auto draw_start = std::chrono::steady_clock::now();
            original_world(self, argument_camera);
            s.desktop_ms = std::chrono::duration<double, std::milli>(
                               std::chrono::steady_clock::now() - draw_start)
                               .count();
        }
    }
    s.stereo = good;
    s.rendering = false;
}

char __fastcall HookMinimapDraw(void *self, void *, void *camera) {
    auto &s = State();
    host->hook_called(HookId::vr_minimap_draw);
    if (s.stereo && !s.hud && !s.minimap_self) {
        s.minimap_self = self;
        s.minimap_camera = camera;
        return 0; // The exploration render caller does not consume the return.
    }
    return original_minimap ? original_minimap(self, camera) : 0;
}
void *__fastcall HookScreenEffectDraw(void *self, void *, void *camera) {
    auto &s = State();
    host->hook_called(HookId::vr_screen_effect_draw);
    if (s.stereo && !s.hud && !s.effect_self) {
        s.effect_self = self;
        s.effect_camera = camera;
        return nullptr;
    }
    return original_effect ? original_effect(self, camera) : nullptr;
}
void DrawPendingHud() {
    auto &s = State();
    // Preserve the native minimap -> fade/effect -> CEGUI ordering. Each draw
    // runs once, either in the alpha target or on the desktop fallback.
    if (s.minimap_self && original_minimap)
        original_minimap(s.minimap_self, s.minimap_camera);
    if (s.effect_self && original_effect)
        original_effect(s.effect_self, s.effect_camera);
    s.minimap_self = s.effect_self = nullptr;
}
bool CompositeHud(IDirect3DDevice9 *d, IDirect3DTexture9 *texture, UINT width, UINT height) {
    ComPtr<IDirect3DStateBlock9> state;
    if (FAILED(d->CreateStateBlock(D3DSBT_ALL, &state)))
        return false;
    struct Vertex {
        float x, y, z, rhw, u, v;
    };
    const float w = static_cast<float>(width) - 0.5F, h = static_cast<float>(height) - 0.5F;
    const Vertex vertices[]{{-0.5F, -0.5F, 0, 1, 0, 0},
                            {w, -0.5F, 0, 1, 1, 0},
                            {-0.5F, h, 0, 1, 0, 1},
                            {w, h, 0, 1, 1, 1}};
    d->SetVertexShader(nullptr);
    d->SetPixelShader(nullptr);
    d->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
    d->SetTexture(0, texture);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    d->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    d->SetRenderState(D3DRS_FOGENABLE, FALSE);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
    d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 15);
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    const HRESULT result = d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(Vertex));
    state->Apply();
    return SUCCEEDED(result);
}
void *__fastcall HookUiDraw(void *self, void *, void *camera) {
    auto &s = State();
    host->hook_called(HookId::vr_ui_draw);
    if (!original_ui)
        return nullptr;
    const auto fallback = [&]() {
        s.stereo = false; // Preserve UI usability through the desktop theater.
        DrawPendingHud();
        return original_ui(self, camera);
    };
    if (!s.settings.enabled || !s.stereo || s.hud || s.rendering)
        return fallback();
    auto *d = Device();
    if (!d)
        return fallback();
    ComPtr<IDirect3DSurface9> saved_rt, saved_depth;
    auto &hud_surface = s.hud_surface;
    auto &hud_texture = s.hud_texture;
    D3DSURFACE_DESC desc{};
    D3DVIEWPORT9 viewport{};
    if (FAILED(d->GetRenderTarget(0, &saved_rt)) || FAILED(saved_rt->GetDesc(&desc)) ||
        FAILED(d->GetViewport(&viewport)))
        return fallback();
    d->GetDepthStencilSurface(&saved_depth);
    D3DSURFACE_DESC old_desc{};
    if (hud_surface)
        hud_surface->GetDesc(&old_desc);
    if (old_desc.Width != desc.Width || old_desc.Height != desc.Height) {
        hud_surface.Reset();
        hud_texture.Reset();
    }
    if (!hud_texture &&
        (FAILED(d->CreateTexture(desc.Width, desc.Height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
                                 D3DPOOL_DEFAULT, &hud_texture, nullptr)) ||
         FAILED(hud_texture->GetSurfaceLevel(0, &hud_surface))))
        return fallback();
    d->SetDepthStencilSurface(nullptr);
    if (FAILED(d->SetRenderTarget(0, hud_surface.Get()))) {
        d->SetDepthStencilSurface(saved_depth.Get());
        return fallback();
    }
    d->SetViewport(&viewport);
    d->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1, 0);
    DWORD separate{}, source{}, destination{};
    d->GetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, &separate);
    d->GetRenderState(D3DRS_SRCBLENDALPHA, &source);
    d->GetRenderState(D3DRS_DESTBLENDALPHA, &destination);
    d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, TRUE);
    d->SetRenderState(D3DRS_SRCBLENDALPHA, D3DBLEND_ONE);
    d->SetRenderState(D3DRS_DESTBLENDALPHA, D3DBLEND_INVSRCALPHA);
    DrawPendingHud();
    void *result = original_ui(self, camera);
    if (host->hosted && host->overlay_open()) {
        D3DDEVICE_CREATION_PARAMETERS params{};
        if (SUCCEEDED(d->GetCreationParameters(&params))) {
            host->overlay_draw(d, params.hFocusWindow);
        }
    }
    EndDeviceScene(d);
    const bool show_hud = s.ui_visible || (host->hosted && host->overlay_open());
    s.hud = !show_hud || Capture(d, hud_surface.Get(), VrTextureBridge::hud, false);
    d->SetRenderTarget(0, saved_rt.Get());
    d->SetDepthStencilSurface(saved_depth.Get());
    d->SetViewport(&viewport);
    d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, separate);
    d->SetRenderState(D3DRS_SRCBLENDALPHA, source);
    d->SetRenderState(D3DRS_DESTBLENDALPHA, destination);
    if (!StartDeviceScene(d) ||
        (show_hud && !CompositeHud(d, hud_texture.Get(), desc.Width, desc.Height))) {
        s.hud = false;
        Report("desktop HUD compositing failed");
    }
    if (!s.hud)
        s.stereo = false;
    return result;
}
int __cdecl HookShowRaster(void *camera) {
    auto &s = State();
    host->hook_called(HookId::vr_show_raster);
    host->render_event(PAL4_MOD_BEFORE);
    if (host->hosted && host->overlay_open() && !s.stereo) {
        if (auto* device = Device()) {
            D3DDEVICE_CREATION_PARAMETERS params{};
            if (SUCCEEDED(device->GetCreationParameters(&params))) {
                const bool opened = SUCCEEDED(device->BeginScene());
                host->overlay_draw(device, params.hFocusWindow);
                if (opened) device->EndScene();
            }
        }
    }
    // Protect nonstandard render paths that omit the usual CEGUI draw.
    DrawPendingHud();
    if (s.settings.enabled && !s.rendering && BeginFrame()) {
        auto *d = Device();
        std::string error;
        bool submitted = false;
        if (d) {
            EndDeviceScene(d);
            if (s.stereo) {
                bool panel_ok = true;
                if (s.hud && (s.ui_visible || (host->hosted && host->overlay_open())))
                    panel_ok = s.session.ShowPanel(s.bridge.Texture(VrTextureBridge::hud), false,
                                                   s.settings, &error, s.story_locked);
                else
                    s.session.HidePanel();
                if (panel_ok) {
                    if (s.gpu_frame) {
                        submitted =
                            s.session.Submit(s.gpu_bridge.Texture(0), s.gpu_bridge.Texture(1),
                                             &error, PAL4_STEAMVR_TEXTURE_D3D12);
                        if (!s.gpu_bridge.FinishSubmission(&s.gpu_error) || !submitted) {
                            s.gpu_active = false;
                            if (!error.empty())
                                s.gpu_error = error;
                        }
                    } else {
                        submitted =
                            s.session.Submit(s.bridge.Texture(VrTextureBridge::left),
                                             s.bridge.Texture(VrTextureBridge::right), &error);
                    }
                }
            } else {
                ComPtr<IDirect3DSurface9> backbuffer;
                if (SUCCEEDED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backbuffer)) &&
                    Capture(d, backbuffer.Get(), VrTextureBridge::theater, true)) {
                    if (s.session.ShowPanel(s.bridge.Texture(VrTextureBridge::theater), true,
                                            s.settings, &error))
                        submitted =
                            s.session.Submit(s.bridge.Texture(VrTextureBridge::black),
                                             s.bridge.Texture(VrTextureBridge::black), &error);
                }
            }
        }
        if (submitted) {
            s.frame_work_ms = std::chrono::duration<double, std::milli>(
                                  std::chrono::steady_clock::now() - s.work_start)
                                  .count();
            s.submitted = true;
            ++s.frames;
            if (s.stereo)
                ++s.stereo_frames;
            if (error.empty())
                s.last_error.clear();
            Publish(s.session.Diagnostic() ? "diagnostic"
                                           : (s.stereo ? "third_person" : "theater"));
#ifndef NDEBUG
            if (s.session.Diagnostic() && s.stereo_frames == 8 && s.stereo) {
                const auto root = InjectDataDirectory() / "vr-diagnostic";
                std::error_code ec;
                std::filesystem::create_directories(root, ec);
                if (!ec) {
                    s.bridge.SaveBmp(VrTextureBridge::left, root / "left.bmp", &error);
                    s.bridge.SaveBmp(VrTextureBridge::right, root / "right.bmp", &error);
                    if (s.hud)
                        s.bridge.SaveBmp(VrTextureBridge::hud, root / "hud.bmp", &error);
                    Log("vr_diagnostic_images=" + root.string());
                }
            }
#endif
        } else {
            s.submitted = false;
            s.session.ClearFrame();
            if (!error.empty())
                Report(error);
            else if (s.last_error.empty())
                Report("VR frame capture or submission failed");
        }
    }
    s.frame_started = false;
    s.stereo = false;
    s.hud = false;
    const int result = original_show ? original_show(camera) : 0;
    host->render_event(PAL4_MOD_AFTER);
    return result;
}
void ReleaseCachedTargets() {
    auto &s = State();
    s.gpu_bridge.ReleaseD3d9Resources();
    s.eye_target.Release();
    s.hud_surface.Reset();
    s.hud_texture.Reset();
    s.bridge.ReleaseD3d9Resources();
}
int __cdecl HookDeviceRelease() {
    if (host->hosted) host->overlay_invalidate(Device());
    ReleaseCachedTargets();
    ++State().device_resets;
    host->hook_called(HookId::vr_device_release);
    return original_device_release ? original_device_release() : 0;
}
LONG __cdecl HookShutdown() {
    auto &s = State();
    s.stopped = true;
    SetVrFramePacingActive(false);
    s.tracking = false;
    s.submitted = false;
    host->hook_called(HookId::vr_shutdown);
    Log("vr_shutdown render-thread cleanup");
    if (host->hosted) host->overlay_shutdown(Device());
    s.session.Shutdown();
    ReleaseCachedTargets();
    s.gpu_bridge.Shutdown();
    s.bridge.Shutdown();
    Publish("stopped");
    return original_shutdown ? original_shutdown() : 0;
}
} // namespace
void InitializeVrGraphicsFactory() {
    auto &s = State();
    if (!s.settings.enabled)
        return;
    if (!HooksAvailable()) {
        Report("VR hooks are incomplete or disabled; desktop rendering retained");
        return;
    }
    std::string pacing_error;
    const bool pacing = InstallVrFramePacing(host->image_base, &pacing_error);
    Log(pacing ? "vr_frame_pacing installed" : pacing_error);
    if (host->hosted || !s.settings.gpu_transfer)
        return;
    const bool installed = InstallVrD3d9On12(host->image_base, &s.gpu_error);
    Log(installed ? "vr_d3d9on12_factory installed"
                                               : "vr_d3d9on12_factory=" + s.gpu_error);
}
void ConfigureVr(const RenderHostV1* services, const VrSettings* settings) {
    host = services;
    auto &s = State();
    s.settings = *settings;
    if (mod_host && services->hosted) {
        VrSettings vr;
        vr.enabled = true;
        vr.render_scale = Setting("render_scale", vr.render_scale);
        vr.units_per_meter = Setting("world_scale", vr.units_per_meter);
        vr.msaa_samples = Setting("msaa_samples", vr.msaa_samples);
        vr.anisotropy = Setting("anisotropy", vr.anisotropy);
        vr.panel_distance = Setting("panel_distance", vr.panel_distance);
        vr.panel_width = Setting("panel_width", vr.panel_width);
        vr.gpu_transfer = Setting("gpu_transfer", vr.gpu_transfer);
        vr.max_head_translation = Setting("max_head_translation", vr.max_head_translation);
        vr.lock_story_camera = Setting("lock_story_camera", vr.lock_story_camera);
        vr.snap_story_camera = Setting("snap_story_camera", vr.snap_story_camera);
        s.settings = vr;
    }
    Publish(s.settings.enabled ? "waiting" : "off");
}
bool StoryCutsEnabled() {
    const auto &s = State();
    return s.settings.enabled && s.settings.lock_story_camera && s.settings.snap_story_camera;
}
void QueueStoryShot(void *camera, const vrmath::RwMatrix &shot) {
    State().shot_camera = camera;
    State().pending_shot = shot;
}
bool VrWantsProxyD3d9On12() noexcept {
    return State().settings.enabled && State().settings.gpu_transfer && HooksAvailable();
}

bool HandleVrHotkey(unsigned message, std::uintptr_t key, std::intptr_t flags) {
    auto &s = State();
    if (!s.settings.enabled || (key != VK_F9 && key != VK_F11))
        return false;
    if (message == WM_KEYUP || message == WM_SYSKEYUP)
        return true;
    if (message != WM_KEYDOWN && message != WM_SYSKEYDOWN)
        return false;
    if ((flags & (std::intptr_t{1} << 30)) == 0) {
        if (key == VK_F9) {
            s.pending_recenter = true;
            if (!s.session.Ready()) s.initialization_attempted = false;
            Log("vr_recenter requested");
        } else {
            s.force_theater = !s.force_theater;
            Log(s.force_theater ? "vr_force_theater=1"
                                                             : "vr_force_theater=0");
        }
    }
    return true;
}
void ToggleVrUi() {
    auto &s = State();
    if (!s.settings.enabled)
        return;
    s.ui_visible = !s.ui_visible;
    if (!s.ui_visible)
        s.session.HidePanel();
    Log(s.ui_visible ? "vr_ui_visible=1" : "vr_ui_visible=0");
}
bool VrEnabled() {
    return State().settings.enabled;
}
bool VrGamepadInputAllowed() {
    auto &s = State();
    return !s.settings.enabled || !s.session.Ready() || (s.tracking && s.session.InputAvailable());
}
bool DispatchVrKeyboardInput(std::uint32_t key, bool key_up) {
    auto *device = Device();
    D3DDEVICE_CREATION_PARAMETERS parameters{};
    if (!device || FAILED(device->GetCreationParameters(&parameters)))
        return false;
    // SendInput targets the foreground app (often SteamVR or the desktop).
    // Keep the existing native InputManager mirror, but send its Win32 half
    // to PAL4's own window so dialog confirmation also works in the headset.
    return PostVrWindowKey(parameters.hFocusWindow, key, key_up);
}
std::map<std::string, std::string> VrStatusFields() {
    std::lock_guard lock(status_mutex);
    return status;
}
void *GetVrReplacementForHook(HookId id) {
    switch (id) {
    case HookId::vr_world_draw:
        return reinterpret_cast<void *>(&HookWorldDraw);
    case HookId::vr_ui_draw:
        return reinterpret_cast<void *>(&HookUiDraw);
    case HookId::vr_show_raster:
        return reinterpret_cast<void *>(&HookShowRaster);
    case HookId::vr_shutdown:
        return reinterpret_cast<void *>(&HookShutdown);
    case HookId::vr_minimap_draw:
        return reinterpret_cast<void *>(&HookMinimapDraw);
    case HookId::vr_screen_effect_draw:
        return reinterpret_cast<void *>(&HookScreenEffectDraw);
    case HookId::vr_sampler_state:
        return reinterpret_cast<void *>(&HookSamplerState);
    case HookId::vr_camera_task_init:
        return pal4::inject::VrStoryCameraReplacement();
    case HookId::vr_device_release:
        return reinterpret_cast<void *>(&HookDeviceRelease);
    default:
        return nullptr;
    }
}
void SetVrOriginalTrampoline(HookId id, void *trampoline) {
    switch (id) {
    case HookId::vr_world_draw:
        original_world = reinterpret_cast<WorldDrawFn>(trampoline);
        break;
    case HookId::vr_ui_draw:
        original_ui = reinterpret_cast<UiDrawFn>(trampoline);
        break;
    case HookId::vr_show_raster:
        original_show = reinterpret_cast<ShowRasterFn>(trampoline);
        break;
    case HookId::vr_shutdown:
        original_shutdown = reinterpret_cast<ShutdownFn>(trampoline);
        break;
    case HookId::vr_minimap_draw:
        original_minimap = reinterpret_cast<MinimapDrawFn>(trampoline);
        break;
    case HookId::vr_screen_effect_draw:
        original_effect = reinterpret_cast<UiDrawFn>(trampoline);
        break;
    case HookId::vr_sampler_state:
        original_sampler = reinterpret_cast<SamplerStateFn>(trampoline);
        break;
    case HookId::vr_camera_task_init:
        SetVrStoryCameraOriginal(trampoline);
        break;
    case HookId::vr_device_release:
        original_device_release = reinterpret_cast<DeviceReleaseFn>(trampoline);
        break;
    default:
        break;
    }
}
} // namespace pal4::inject::vr_engine

namespace pal4::inject {
bool RegisterVrSettings(const Pal4ModHostV1* host) {
    vr_engine::mod_host = host;
    return true;
}
const VrRenderAdapter& OfficialVrRenderAdapter() {
    namespace engine = vr_engine;
    static const VrRenderAdapter adapter{
        engine::ConfigureVr, engine::InitializeVrGraphicsFactory, engine::VrWantsProxyD3d9On12,
        engine::VrEnabled, engine::HandleVrHotkey, engine::ToggleVrUi, engine::VrGamepadInputAllowed,
        engine::DispatchVrKeyboardInput, engine::GetVrReplacementForHook, engine::SetVrOriginalTrampoline,
        [](ReportField report, void* context) {
            for (const auto& [name, value] : engine::VrStatusFields()) report(context, name.c_str(), value.c_str());
        }
    };
    return adapter;
}
} // namespace pal4::inject
