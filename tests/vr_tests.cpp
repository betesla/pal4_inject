#ifdef NDEBUG
#undef NDEBUG
#endif
#include "pal4inject/inject_settings.h"
#include "pal4inject/vr_math.h"
#include "vr_input.h"
#include "vr_texture_bridge.h"
#include <cassert>
#include <cmath>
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
void TestSettings() {
    InjectPersistedSettings original;
    original.vr = {true, 123.5F, 0.25F, 1.8F, 2.6F};
    std::string error;
    InjectPersistedSettings parsed;
    assert(ParseInjectPersistedSettings(FormatInjectPersistedSettings(original), &parsed, &error));
    assert(parsed.vr.enabled && Near(parsed.vr.units_per_meter, 123.5F) &&
           Near(parsed.vr.max_head_translation, 0.25F));
    assert(Near(parsed.vr.panel_distance, 1.8F) && Near(parsed.vr.panel_width, 2.6F));
    assert(ParseInjectPersistedSettings("version=11\n", &parsed, &error) && !parsed.vr.enabled);
    for (const char *invalid :
         {"vr_enabled=yes", "vr_units_per_meter=nan", "vr_units_per_meter=0", "vr_panel_width=20",
          "vr_max_head_translation=-1", "vr_panel_distance=inf", "vr_panel_distance=2abc"})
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
    surface.Reset();
    // Holding D3D11 submission textures must not prevent a D3D9 device Reset.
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
    }
    bridge.Shutdown();
    surface.Reset();
    device.Reset();
    d3d.Reset();
    DestroyWindow(window);
}
} // namespace
int main(int argc, char **argv) {
    TestPose();
    TestEyes();
    TestProjection();
    TestSettings();
    TestInputRouting();
    if (argc == 2 && std::string(argv[1]) == "--graphics")
        TestGraphics();
    std::cout << "VR tests passed\n";
}
