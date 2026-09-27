#include "vr_eye_target.h"
#include <algorithm>
#include <cmath>

namespace pal4::inject {
VrEyeSize ChooseVrEyeSize(uint32_t width, uint32_t height, float scale, uint32_t limit) {
    if (!width || !height || !std::isfinite(scale) || scale <= 0 || limit < 64)
        return {};
    const double factor =
        std::min(static_cast<double>(scale), static_cast<double>(limit) / std::max(width, height));
    const auto even = [](double x) { return std::max(64U, static_cast<uint32_t>(x) & ~1U); };
    return {even(width * factor), even(height * factor)};
}
bool VrEyeTarget::Create(IDirect3DDevice9 *device, uint32_t width, uint32_t height, float scale,
                         int requested_samples, std::string *error) {
    if (color_ && depth_ && owner_ == device && requested_width_ == width &&
        requested_height_ == height && requested_scale_ == scale &&
        requested_samples_ == requested_samples)
        return true;
    Release();
    D3DCAPS9 caps{};
    D3DDEVICE_CREATION_PARAMETERS creation{};
    Microsoft::WRL::ComPtr<IDirect3D9> d3d;
    Microsoft::WRL::ComPtr<IDirect3DSwapChain9> swap;
    D3DPRESENT_PARAMETERS present{};
    if (!device || FAILED(device->GetDeviceCaps(&caps)) ||
        FAILED(device->GetCreationParameters(&creation)) || FAILED(device->GetDirect3D(&d3d)) ||
        FAILED(device->GetSwapChain(0, &swap)) || FAILED(swap->GetPresentParameters(&present))) {
        if (error)
            *error = "cannot query VR eye-target capabilities";
        return false;
    }
    size_ = ChooseVrEyeSize(width, height, scale,
                            std::min<DWORD>({4096, caps.MaxTextureWidth, caps.MaxTextureHeight}));
    if (!size_.width || !size_.height)
        return false;
    for (int samples : {8, 4, 2, 0}) {
        if (samples > requested_samples)
            continue;
        const auto msaa = static_cast<D3DMULTISAMPLE_TYPE>(samples);
        DWORD quality{};
        if (FAILED(d3d->CheckDeviceMultiSampleType(creation.AdapterOrdinal, creation.DeviceType,
                                                   D3DFMT_A8R8G8B8, present.Windowed, msaa,
                                                   &quality)))
            continue;
        for (auto format : {D3DFMT_D24S8, D3DFMT_D24X8, D3DFMT_D16}) {
            if (FAILED(d3d->CheckDeviceMultiSampleType(creation.AdapterOrdinal, creation.DeviceType,
                                                       format, present.Windowed, msaa, &quality)))
                continue;
            color_.Reset();
            depth_.Reset();
            if (SUCCEEDED(device->CreateRenderTarget(size_.width, size_.height, D3DFMT_A8R8G8B8,
                                                     msaa, 0, FALSE, &color_, nullptr)) &&
                SUCCEEDED(device->CreateDepthStencilSurface(size_.width, size_.height, format, msaa,
                                                            0, TRUE, &depth_, nullptr))) {
                samples_ = samples;
                owner_ = device;
                requested_width_ = width;
                requested_height_ = height;
                requested_scale_ = scale;
                requested_samples_ = requested_samples;
                return true;
            }
        }
    }
    color_.Reset();
    depth_.Reset();
    if (error)
        *error = "VR eye color/depth allocation failed";
    return false;
}
void VrEyeTarget::Release() {
    color_.Reset();
    depth_.Reset();
    owner_ = nullptr;
}
bool VrEyeTarget::BindAndClear(IDirect3DDevice9 *device, D3DCOLOR color) {
    const D3DVIEWPORT9 viewport{0, 0, size_.width, size_.height, 0, 1};
    return SUCCEEDED(device->SetDepthStencilSurface(nullptr)) &&
           SUCCEEDED(device->SetRenderTarget(0, color_.Get())) &&
           SUCCEEDED(device->SetDepthStencilSurface(depth_.Get())) &&
           SUCCEEDED(device->SetViewport(&viewport)) &&
           SUCCEEDED(device->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, color, 1, 0));
}
} // namespace pal4::inject
