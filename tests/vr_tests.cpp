#ifdef NDEBUG
#undef NDEBUG
#endif
#include "pal4inject/ida_addresses.h"
#include "pal4inject/inject_settings.h"
#include "pal4inject/vr_comfort.h"
#include "pal4inject/vr_math.h"
#include "vr_eye_target.h"
#include "vr_frame_pacing.h"
#include "vr_gpu_bridge.h"
#include "vr_input.h"
#include "vr_texture_bridge.h"
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <string>

using namespace pal4::inject;
using namespace pal4::inject::vrmath;
using Microsoft::WRL::ComPtr;
namespace {
bool Near(float a, float b) {
    return std::fabs(a - b) < 0.0001F;
}
void TestFramePacing() {
    auto *memory = static_cast<unsigned char *>(
        VirtualAlloc(nullptr, 0x450000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    assert(memory);
    const auto base = reinterpret_cast<std::uintptr_t>(memory);
    auto *code = reinterpret_cast<unsigned char *>(
        ida::ResolveRuntimeAddress(base, ida::kVrFrameThresholdInstruction));
    auto *native =
        reinterpret_cast<float *>(ida::ResolveRuntimeAddress(base, ida::kVrNativeFrameThreshold));
    *native = 1.0F / 60.0F;
    std::string error;
    assert(!InstallVrFramePacing(base, &error)); // wrong opcode must be rejected
    code[0] = 0xD8;
    code[1] = 0x1D;
    assert(!InstallVrFramePacing(base, &error)); // wrong operand must be rejected
    auto operand = reinterpret_cast<std::uintptr_t>(native);
    std::memcpy(code + 2, &operand, 4);
    code[6] = 0xDF; // next instruction is preserved
    assert(InstallVrFramePacing(base, &error));
    std::memcpy(&operand, code + 2, 4);
    auto *threshold = reinterpret_cast<float *>(operand);
    assert(*threshold == *native && !VrFramePacingActive());
    SetVrFramePacingActive(true);
    assert(*threshold == 0 && VrFramePacingActive());
    assert(*native == 1.0F / 60.0F && code[6] == 0xDF);
    SetVrFramePacingActive(false);
    assert(*threshold == *native && !VrFramePacingActive());
    VirtualFree(memory, 0, MEM_RELEASE);
}
void TestUiChord() {
    VrUiChord c;
    constexpr auto both = VrUiChord::mask;
    constexpr auto l = VrUiChord::left;
    constexpr auto r = VrUiChord::right;
    assert(!c.Update(both, 0).toggle); // held on connection
    c.Update(0, 1);
    auto out = c.Update(l | 0x1000, 10);
    assert(out.buttons == 0x1000 && !out.toggle); // A is not delayed
    out = c.Update(both, 80);
    assert(out.toggle && !out.buttons);
    assert(!c.Update(both, 1000).toggle);
    assert(!c.Update(r, 1010).buttons);
    assert(!c.Update(both, 1020).toggle); // both must release
    c.Update(0, 1030);
    assert(c.Update(both, 1040).toggle);
    c.Update(0, 1050);
    assert(!c.Update(r, 1100).buttons);
    assert(c.Update(0, 1120).buttons == r); // short single tap
    assert(!c.Update(0, 1140).buttons);
    assert(!c.Update(l, 1200).buttons);
    assert(c.Update(l, 1350).buttons == l);
    assert(!c.Update(both, 1360).toggle); // already committed single
    c.Reset();                            // dashboard or disconnect
    assert(!c.Update(both, 2000).toggle);
    c.Update(0, 2010);
    c.Update(l, 0xfffffff0U);
    assert(c.Update(l, 0x90U).buttons == l); // clock wrap
}
void TestPose() {
    Pose p{};
    p.m[0][0] = 0;
    p.m[0][2] = 1;
    p.m[2][0] = -1;
    p.m[2][2] = 0;
    p.m[0][3] = 3;
    p.m[1][3] = 2;
    assert(IsRigidPose(p));
    const auto identity = Multiply(Inverse(p), p);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j)
            assert(Near(identity.m[i][j], i == j ? 1.0F : 0.0F));
    const auto centered = RelativeHead(RecenterOrigin(p), p, 0.5F);
    assert(Near(centered.m[0][3], 0));
    assert(Near(centered.m[0][0], 1));
    p.m[0][3] += 3;
    const auto limited = RelativeHead(Pose{}, p, 0.5F);
    const float length =
        std::sqrt(limited.m[0][3] * limited.m[0][3] + limited.m[1][3] * limited.m[1][3] +
                  limited.m[2][3] * limited.m[2][3]);
    assert(Near(length, 0.5F));
    const auto fixed = RelativeHead(Pose{}, p, 0);
    assert(Near(fixed.m[0][3], 0));
    p.m[0][0] = std::numeric_limits<float>::quiet_NaN();
    assert(!IsRigidPose(p));
    p = {};
    p.m[0][0] = -1;
    assert(!IsRigidPose(p));
    // Recenter while pitching 30 degrees keeps the horizon level.
    p = {};
    p.m[1][1] = 0.8660254F;
    p.m[1][2] = -0.5F;
    p.m[2][1] = 0.5F;
    p.m[2][2] = 0.8660254F;
    const auto origin = RecenterOrigin(p);
    assert(Near(origin.m[1][1], 1));
    assert(Near(RelativeHead(origin, p, 0.5F).m[1][2], -0.5F));
}
void TestEyes() {
    RwMatrix base{};
    base.position = {100, 200, 300};
    Pose left{}, right{};
    left.m[0][3] = -0.032F;
    right.m[0][3] = 0.032F;
    const auto l = EyeCamera(base, Pose{}, left, 100), r = EyeCamera(base, Pose{}, right, 100);
    // Native RW 'right' points to screen-left after the engine view conversion.
    assert(Near(l.position.x, 103.2F));
    assert(Near(r.position.x, 96.8F));
    assert(Near(l.at.z, 1));
    assert(Near(l.up.y, 1));
    Pose head{};
    head.m[0][3] = 0.1F;
    head.m[2][3] = -0.2F;
    const auto shifted = EyeCamera(base, head, Pose{}, 100);
    assert(Near(shifted.position.x, 90));
    assert(Near(shifted.position.z, 320));
    head = {};
    head.m[0][0] = 0;
    head.m[0][2] = -1;
    head.m[2][0] = 1;
    head.m[2][2] = 0;
    const auto turned = EyeCamera(base, head, Pose{}, 100);
    assert(Near(turned.at.x, -1));
    assert(Near(turned.position.x, base.position.x));
    assert(Near(base.right.x, 1)); // Inputs are not mutated.
}
void TestProjection() {
    Projection p{};
    assert(MakeProjection(-0.8F, 1.2F, -1.1F, 0.9F, 5, 1000, &p));
    const auto project = [&](float x, float y, float z, int col) {
        return (x * p.m[0][col] + y * p.m[1][col] + z * p.m[2][col] + p.m[3][col]) / z;
    };
    assert(Near(project(-0.8F * 5, 0, 5, 0), -1));
    assert(Near(project(1.2F * 5, 0, 5, 0), 1));
    assert(Near(project(0, 1.1F * 5, 5, 1), 1));
    assert(Near(project(0, -0.9F * 5, 5, 1), -1));
    assert(Near(project(0, 0, 5, 2), 0));
    assert(Near(project(0, 0, 1000, 2), 1));
    assert(!MakeProjection(1, -1, -1, 1, 1, 100, &p));
    assert(!MakeProjection(-1, 1, -1, 1, 0, 100, &p));
    assert(!MakeProjection(-1, 1, -1, 1, 100, 1, &p));
    assert(!MakeProjection(-1, 1, -1, 1, 1, std::numeric_limits<float>::infinity(), &p));
}
void TestComfort() {
    VrComfortCamera camera;
    RwMatrix native{};
    native.position = {10, 20, 30};
    camera.Select(native, 1, false, 0);
    native.position = {400, 500, 600};
    native.at = {1, 0, 0};
    const auto frozen = camera.Select(native, 1, true, 20);
    assert(camera.Locked() && Near(frozen.position.x, 10) && Near(frozen.at.z, 1));
    Pose head{};
    head.m[0][3] = 0.1F;
    assert(Near(EyeCamera(frozen, head, Pose{}, 50).position.x, 5));
    camera.Select(native, 1, false, 100);
    assert(Near(camera.Select(native, 1, true, 400).position.x, 10));
    camera.Select(native, 1, false, 1000);
    assert(camera.Locked());
    assert(Near(camera.Select(native, 1, false, 1600).position.x, 400));
    assert(!camera.Locked());
    camera.Select(native, 1, true, 1700);
    native.position.x = 700;
    assert(Near(camera.Select(native, 2, true, 1800).position.x, 700));
    camera.Reset();
    native.position.x = 900;
    assert(Near(camera.Select(native, 2, true, 1900).position.x, 900));
    // Cut in the same frame, ignore intermediate poses, then cut again.
    RwMatrix endpoint{};
    endpoint.position = {1200, 30, 40};
    assert(Near(camera.Select(native, 2, true, 2000, &endpoint).position.x, 1200));
    native.position.x = 1000;
    assert(Near(camera.Select(native, 2, true, 2016).position.x, 1200));
    endpoint.position.x = -500;
    assert(Near(camera.Select(native, 2, true, 2032, &endpoint).position.x, -500));
    assert(Near(camera.Select(native, 2, false, 2100).position.x, -500));
    assert(Near(camera.Select(native, 2, false, 2700).position.x, 1000));

    VrPanelAnchor panel;
    const auto placed = panel.Place(Pose{}, 0, 2, false);
    assert(Near(placed.m[2][3], -2));
    head.m[0][0] = 0;
    head.m[0][2] = 1;
    head.m[2][0] = -1;
    head.m[2][2] = 0;
    const auto still = panel.Place(head, 0, 2, false);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j)
            assert(Near(placed.m[i][j], still.m[i][j]));
    assert(Near(panel.Place(head, 0, 2, true).m[0][3], -1.9F));
    assert(Near(panel.Place(Pose{}, 1, 2, false).m[0][3], 0));
    panel.Reset();
    assert(Near(panel.Place(head, 1, 2, false).m[0][3], -1.9F));
    Pose eye{};
    eye.m[0][3] = 0.032F;
    assert(Near(EyeCamera(RwMatrix{}, Pose{}, eye, 100).position.x,
                2 * EyeCamera(RwMatrix{}, Pose{}, eye, 50).position.x));
}
void TestEyeSize() {
    auto size = ChooseVrEyeSize(1800, 2000, 1, 4096);
    assert(size.width == 1800 && size.height == 2000);
    size = ChooseVrEyeSize(1800, 2000, 0.75F, 4096);
    assert(size.width == 1350 && size.height == 1500);
    size = ChooseVrEyeSize(3600, 4000, 1.5F, 4096);
    assert(size.width == 3686 && size.height == 4096);
    assert(ChooseVrEyeSize(1801, 2001, 1, 4096).width == 1800);
    assert(!ChooseVrEyeSize(0, 2000, 1, 4096).width);
    assert(!ChooseVrEyeSize(2000, 2000, NAN, 4096).width);
}
void TestSettings() {
    InjectPersistedSettings original;
    original.vr = {true, 123.5F, 0.25F, 1.8F, 2.6F};
    original.vr.render_scale = 0.75F;
    original.vr.msaa_samples = 8;
    original.vr.anisotropy = 4;
    original.vr.lock_story_camera = false;
    original.vr.snap_story_camera = false;
    original.vr.gpu_transfer = true;
    std::string error;
    InjectPersistedSettings parsed;
    assert(ParseInjectPersistedSettings(FormatInjectPersistedSettings(original), &parsed, &error));
    assert(parsed.vr.enabled && Near(parsed.vr.units_per_meter, 123.5F) &&
           Near(parsed.vr.max_head_translation, 0.25F));
    assert(Near(parsed.vr.panel_distance, 1.8F) && Near(parsed.vr.panel_width, 2.6F));
    assert(Near(parsed.vr.render_scale, 0.75F) && parsed.vr.msaa_samples == 8 &&
           parsed.vr.anisotropy == 4 && !parsed.vr.lock_story_camera &&
           !parsed.vr.snap_story_camera && parsed.vr.gpu_transfer);
    assert(ParseInjectPersistedSettings("version=11\n", &parsed, &error) && !parsed.vr.enabled);
    assert(parsed.vr.lock_story_camera && parsed.vr.snap_story_camera &&
           parsed.vr.msaa_samples == 4 && parsed.vr.anisotropy == 16 &&
           Near(parsed.vr.units_per_meter, 50));
    for (const char *invalid :
         {"vr_enabled=yes", "vr_units_per_meter=nan", "vr_units_per_meter=0", "vr_panel_width=20",
          "vr_max_head_translation=-1", "vr_panel_distance=inf", "vr_panel_distance=2abc",
          "vr_render_scale=0", "vr_render_scale=nan", "vr_render_scale=1.6", "vr_msaa_samples=3",
          "vr_msaa_samples=4abc", "vr_anisotropy=0", "vr_anisotropy=32", "vr_lock_story_camera=yes",
          "vr_snap_story_camera=2", "vr_gpu_transfer=2"})
        assert(
            !ParseInjectPersistedSettings(std::string("version=11\n") + invalid, &parsed, &error));
}
void TestInputRouting() {
    VrInputGate gate;
    assert(gate.Accept(true, true));
    assert(!gate.Accept(false, true)); // SteamVR consumes A.
    assert(!gate.Accept(true, true));  // Closing the dashboard while holding A.
    assert(gate.Accept(true, false));  // Release, then allow a fresh press.
    assert(gate.Accept(true, true));
    assert(!gate.Accept(false, false));
    assert(!gate.Accept(true, true)); // A new press during focus loss is discarded.
    assert(gate.Accept(true, false));
    HWND target = CreateWindowExW(0, L"STATIC", L"VR target", 0, 0, 0, 1, 1, HWND_MESSAGE, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    HWND other = CreateWindowExW(0, L"STATIC", L"unrelated target", 0, 0, 0, 1, 1, HWND_MESSAGE,
                                 nullptr, GetModuleHandleW(nullptr), nullptr);
    assert(target && other);
    assert(PostVrWindowKey(target, VK_SPACE, false));
    assert(PostVrWindowKey(target, VK_SPACE, true));
    MSG message{};
    assert(!PeekMessageW(&message, other, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE));
    assert(PeekMessageW(&message, target, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE));
    assert(message.message == WM_KEYDOWN && message.wParam == VK_SPACE);
    assert(PeekMessageW(&message, target, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE));
    assert(message.message == WM_KEYUP && message.wParam == VK_SPACE);
    assert((static_cast<unsigned long>(message.lParam) & 0xC0000000UL) == 0xC0000000UL);
    assert(!PostVrWindowKey(nullptr, VK_SPACE, false));
    assert(!PostVrWindowKey(GetDesktopWindow(), VK_SPACE, false));
    DestroyWindow(target);
    DestroyWindow(other);
}
void CheckPixel(ID3D11Texture2D *texture, uint32_t expected) {
    ComPtr<ID3D11Device> device;
    texture->GetDevice(&device);
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    assert(SUCCEEDED(device->CreateTexture2D(&desc, nullptr, &staging)));
    context->CopyResource(staging.Get(), texture);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    assert(SUCCEEDED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)));
    assert(*static_cast<uint32_t *>(mapped.pData) == expected);
    context->Unmap(staging.Get(), 0);
}
void CheckGpuPixel(vr::D3D12TextureData_t *texture, uint32_t expected) {
    ComPtr<ID3D12Device> device;
    assert(SUCCEEDED(texture->m_pResource->GetDevice(IID_PPV_ARGS(&device))));
    const auto desc = texture->m_pResource->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 size{};
    device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &size);
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = size;
    rd.Height = 1;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    ComPtr<ID3D12Resource> staging;
    assert(SUCCEEDED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd,
                                                     D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                     IID_PPV_ARGS(&staging))));
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    assert(SUCCEEDED(
        device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))));
    assert(SUCCEEDED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(),
                                               nullptr, IID_PPV_ARGS(&list))));
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {texture->m_pResource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE};
    list->ResourceBarrier(1, &b);
    D3D12_TEXTURE_COPY_LOCATION from{}, to{};
    from.pResource = texture->m_pResource;
    from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    to.pResource = staging.Get();
    to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    to.PlacedFootprint = footprint;
    list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
    list->ResourceBarrier(1, &b);
    assert(SUCCEEDED(list->Close()));
    ID3D12CommandList *lists[]{list.Get()};
    texture->m_pCommandQueue->ExecuteCommandLists(1, lists);
    ComPtr<ID3D12Fence> fence;
    assert(SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))));
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    assert(event && SUCCEEDED(texture->m_pCommandQueue->Signal(fence.Get(), 1)));
    assert(SUCCEEDED(fence->SetEventOnCompletion(1, event)));
    assert(WaitForSingleObject(event, 5000) == WAIT_OBJECT_0);
    CloseHandle(event);
    void *pixels{};
    assert(SUCCEEDED(staging->Map(0, nullptr, &pixels)));
    for (UINT y = 0; y < desc.Height; ++y) {
        auto *row = reinterpret_cast<uint32_t *>(static_cast<char *>(pixels) +
                                                 y * footprint.Footprint.RowPitch);
        assert(row[0] == expected && row[desc.Width - 1] == expected);
    }
    staging->Unmap(0, nullptr);
}
void TestGpuBridge() {
    HWND window = CreateWindowW(L"STATIC", L"VR GPU test", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr,
                                GetModuleHandleW(nullptr), nullptr);
    auto factory = reinterpret_cast<PFN_Direct3DCreate9On12>(
        GetProcAddress(GetModuleHandleW(L"d3d9.dll"), "Direct3DCreate9On12"));
    assert(factory && window);
    D3D9ON12_ARGS args{};
    args.Enable9On12 = TRUE;
    ComPtr<IDirect3D9> d3d;
    d3d.Attach(factory(D3D_SDK_VERSION, &args, 1));
    assert(d3d);
    D3DPRESENT_PARAMETERS p{};
    p.Windowed = TRUE;
    p.SwapEffect = D3DSWAPEFFECT_DISCARD;
    p.BackBufferWidth = p.BackBufferHeight = 64;
    p.BackBufferFormat = D3DFMT_X8R8G8B8;
    p.hDeviceWindow = window;
    ComPtr<IDirect3DDevice9> device;
    assert(SUCCEEDED(d3d->CreateDevice(0, D3DDEVTYPE_HAL, window,
                                       D3DCREATE_HARDWARE_VERTEXPROCESSING, &p, &device)));
    ComPtr<IDirect3DTexture9> managed;
    assert(SUCCEEDED(
        device->CreateTexture(32, 32, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &managed, nullptr)));
    VrGpuBridge bridge;
    std::string error;
    assert(bridge.Initialize(device.Get(), &error));
    for (int phase = 0; phase < 2; ++phase) {
        ComPtr<IDirect3DSurface9> surface, back;
        assert(SUCCEEDED(device->GetRenderTarget(0, &back)));
        assert(SUCCEEDED(device->CreateRenderTarget(
            phase ? 130 : 64, 64, D3DFMT_A8R8G8B8,
            phase ? D3DMULTISAMPLE_2_SAMPLES : D3DMULTISAMPLE_NONE, 0, FALSE, &surface, nullptr)));
        for (unsigned frame = 0; frame < 9; ++frame) {
            for (int eye = 0; eye < 2; ++eye) {
                const uint32_t color = 0xFF102030 + frame * 0x10101 + eye * 0x30201;
                assert(SUCCEEDED(device->SetRenderTarget(0, surface.Get())));
                assert(SUCCEEDED(device->Clear(0, nullptr, D3DCLEAR_TARGET, color, 1, 0)));
                assert(SUCCEEDED(device->SetRenderTarget(0, back.Get())));
                assert(bridge.Capture(device.Get(), surface.Get(), eye, &error));
                CheckGpuPixel(bridge.Texture(eye), color);
            }
            assert(bridge.FinishSubmission(&error));
        }
        surface.Reset();
        back.Reset();
        bridge.ReleaseD3d9Resources();
        assert(SUCCEEDED(device->Reset(&p))); // Submitted D3D12 textures remain alive.
    }
    bridge.Shutdown();
    managed.Reset();
    device.Reset();
    d3d.Reset();
    DestroyWindow(window);
}
void TestGraphics() {
    HWND window = CreateWindowExW(0, L"STATIC", L"PAL4 VR bridge test", WS_POPUP, 0, 0, 64, 32,
                                  nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    assert(window);
    ComPtr<IDirect3D9> d3d;
    d3d.Attach(Direct3DCreate9(D3D_SDK_VERSION));
    assert(d3d);
    D3DPRESENT_PARAMETERS present{};
    present.Windowed = TRUE;
    present.SwapEffect = D3DSWAPEFFECT_DISCARD;
    present.BackBufferWidth = 64;
    present.BackBufferHeight = 32;
    present.BackBufferFormat = D3DFMT_X8R8G8B8;
    present.hDeviceWindow = window;
    ComPtr<IDirect3DDevice9> device;
    assert(SUCCEEDED(d3d->CreateDevice(0, D3DDEVTYPE_HAL, window,
                                       D3DCREATE_SOFTWARE_VERTEXPROCESSING, &present, &device)));
    VrTextureBridge bridge;
    std::string error;
    assert(bridge.Initialize(0, &error));
    ComPtr<IDirect3DSurface9> surface;
    assert(SUCCEEDED(device->CreateRenderTarget(64, 32, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0,
                                                FALSE, &surface, nullptr)));
    assert(SUCCEEDED(device->ColorFill(surface.Get(), nullptr, 0x80602010)));
    assert(bridge.Capture(device.Get(), surface.Get(), VrTextureBridge::hud, false, &error));
    CheckPixel(bridge.Texture(VrTextureBridge::hud), 0x80602010);
    assert(bridge.Capture(device.Get(), surface.Get(), VrTextureBridge::left, true, &error));
    CheckPixel(bridge.Texture(VrTextureBridge::left), 0xFF602010);
    const auto allocations = bridge.Allocations();
    assert(SUCCEEDED(device->ColorFill(surface.Get(), nullptr, 0x20123456)));
    assert(bridge.Capture(device.Get(), surface.Get(), VrTextureBridge::left, true, &error));
    assert(bridge.Allocations() == allocations);
    CheckPixel(bridge.Texture(VrTextureBridge::left), 0xFF123456);
    surface.Reset();
    // Holding D3D11 submission textures must not prevent a D3D9 device Reset.
    bridge.ReleaseD3d9Resources();
    assert(SUCCEEDED(device->Reset(&present)));
    DWORD quality = 0;
    if (SUCCEEDED(d3d->CheckDeviceMultiSampleType(0, D3DDEVTYPE_HAL, D3DFMT_A8R8G8B8, TRUE,
                                                  D3DMULTISAMPLE_2_SAMPLES, &quality))) {
        assert(SUCCEEDED(device->CreateRenderTarget(
            64, 32, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_2_SAMPLES, 0, FALSE, &surface, nullptr)));
        ComPtr<IDirect3DSurface9> back;
        device->GetRenderTarget(0, &back);
        device->SetRenderTarget(0, surface.Get());
        device->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF123456, 1, 0);
        device->SetRenderTarget(0, back.Get());
        assert(bridge.Capture(device.Get(), surface.Get(), VrTextureBridge::right, true, &error));
        CheckPixel(bridge.Texture(VrTextureBridge::right), 0xFF123456);
        assert(bridge.Mirror(device.Get(), surface.Get(), back.Get()));
        assert(bridge.Capture(device.Get(), back.Get(), VrTextureBridge::theater, true, &error));
        CheckPixel(bridge.Texture(VrTextureBridge::theater), 0xFF123456);
    }
    surface.Reset();
    {
        ComPtr<IDirect3DSurface9> desktop;
        assert(SUCCEEDED(device->GetRenderTarget(0, &desktop)));
        VrEyeTarget target;
        assert(target.Create(device.Get(), 1440, 1600, 1, 4, &error));
        auto *reused = target.Surface();
        assert(target.Create(device.Get(), 1440, 1600, 1, 4, &error) && target.Surface() == reused);
        assert(target.Size().width == 1440 && target.Size().height == 1600);
        assert(target.BindAndClear(device.Get(), 0xFF789ABC));
        D3DVIEWPORT9 viewport{};
        assert(SUCCEEDED(device->GetViewport(&viewport)) && viewport.Width == 1440);
        assert(bridge.Capture(device.Get(), target.Surface(), VrTextureBridge::left, true, &error));
        CheckPixel(bridge.Texture(VrTextureBridge::left), 0xFF789ABC);
        device->SetDepthStencilSurface(nullptr);
        device->SetRenderTarget(0, desktop.Get());
    }
    bridge.ReleaseD3d9Resources();
    assert(SUCCEEDED(device->Reset(&present)));
    bridge.Shutdown();
    surface.Reset();
    device.Reset();
    d3d.Reset();
    DestroyWindow(window);
}
} // namespace
int main(int argc, char **argv) {
    TestFramePacing();
    TestUiChord();
    TestPose();
    TestEyes();
    TestProjection();
    TestComfort();
    TestEyeSize();
    TestSettings();
    TestInputRouting();
    if (argc == 2 && std::string(argv[1]) == "--graphics")
        TestGraphics();
    if (argc == 2 && std::string(argv[1]) == "--gpu")
        TestGpuBridge();
    std::cout << "VR tests passed\n";
}
