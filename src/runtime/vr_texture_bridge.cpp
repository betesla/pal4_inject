#include "vr_texture_bridge.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <dxgi.h>
#include <fstream>

namespace pal4::inject {
using Microsoft::WRL::ComPtr;
namespace {
bool Failed(HRESULT hr, const char *operation, std::string *error) {
    if (SUCCEEDED(hr))
        return false;
    if (error)
        *error =
            std::string(operation) + " HRESULT=" + std::to_string(static_cast<unsigned long>(hr));
    return true;
}
} // namespace
bool VrTextureBridge::Initialize(int index, std::string *error) {
    if (device_)
        return true;
    ComPtr<IDXGIFactory1> factory;
    ComPtr<IDXGIAdapter1> adapter;
    if (Failed(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1", error))
        return false;
    if (index < 0)
        return !Failed(E_FAIL, "SteamVR did not identify a DXGI adapter", error);
    if (Failed(factory->EnumAdapters1(static_cast<UINT>(index), &adapter), "SteamVR DXGI adapter",
               error))
        return false;
    const D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                     D3D_FEATURE_LEVEL_10_0};
    if (Failed(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                 D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 3, D3D11_SDK_VERSION,
                                 &device_, nullptr, &context_),
               "D3D11CreateDevice", error))
        return false;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = 16;
    desc.Height = 16;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    const std::array<uint32_t, 256> pixels{};
    D3D11_SUBRESOURCE_DATA data{pixels.data(), 64, 0};
    if (Failed(device_->CreateTexture2D(&desc, &data, &textures_[black]), "black texture", error)) {
        Shutdown();
        return false;
    }
    return true;
}
void VrTextureBridge::Shutdown() {
    ReleaseD3d9Resources();
    for (auto &t : textures_)
        t.Reset();
    context_.Reset();
    device_.Reset();
}
void VrTextureBridge::ReleaseD3d9Resources() {
    for (auto &buffer : readbacks_)
        buffer = {};
}
bool VrTextureBridge::Mirror(IDirect3DDevice9 *device, IDirect3DSurface9 *source,
                             IDirect3DSurface9 *desktop) {
    if (readbacks_[right].resolve)
        source = readbacks_[right].resolve.Get();
    D3DSURFACE_DESC from{}, to{};
    if (!source || !desktop || FAILED(source->GetDesc(&from)) || FAILED(desktop->GetDesc(&to)) ||
        to.MultiSampleType != D3DMULTISAMPLE_NONE)
        return false;
    const double scale = (std::min)(double(to.Width) / from.Width, double(to.Height) / from.Height);
    const LONG w = static_cast<LONG>(from.Width * scale),
               h = static_cast<LONG>(from.Height * scale);
    RECT area{(static_cast<LONG>(to.Width) - w) / 2, (static_cast<LONG>(to.Height) - h) / 2, 0, 0};
    area.right = area.left + w;
    area.bottom = area.top + h;
    return SUCCEEDED(device->ColorFill(desktop, nullptr, 0xFF000000)) &&
           SUCCEEDED(device->StretchRect(source, nullptr, desktop, &area, D3DTEXF_LINEAR));
}
bool VrTextureBridge::SaveBmp(Slot slot, const std::filesystem::path &path, std::string *error) {
    if (slot < left || slot >= count || !device_ || !textures_[slot])
        return !Failed(E_FAIL, "diagnostic texture unavailable", error);
    D3D11_TEXTURE2D_DESC desc{};
    textures_[slot]->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    if (Failed(device_->CreateTexture2D(&desc, nullptr, &staging), "diagnostic staging", error))
        return false;
    context_->CopyResource(staging.Get(), textures_[slot].Get());
    D3D11_MAPPED_SUBRESOURCE map{};
    if (Failed(context_->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map), "diagnostic map", error))
        return false;
    BITMAPFILEHEADER file{};
    BITMAPINFOHEADER info{};
    file.bfType = 0x4D42;
    file.bfOffBits = sizeof(file) + sizeof(info);
    file.bfSize = file.bfOffBits + desc.Width * desc.Height * 4;
    info.biSize = sizeof(info);
    info.biWidth = static_cast<LONG>(desc.Width);
    info.biHeight = -static_cast<LONG>(desc.Height);
    info.biPlanes = 1;
    info.biBitCount = 32;
    info.biCompression = BI_RGB;
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char *>(&file), sizeof(file));
    out.write(reinterpret_cast<const char *>(&info), sizeof(info));
    for (UINT y = 0; y < desc.Height; ++y)
        out.write(static_cast<const char *>(map.pData) + static_cast<size_t>(y) * map.RowPitch,
                  desc.Width * 4);
    context_->Unmap(staging.Get(), 0);
    if (!out) {
        if (error)
            *error = "cannot write diagnostic BMP";
        return false;
    }
    return true;
}
bool VrTextureBridge::Capture(IDirect3DDevice9 *dev, IDirect3DSurface9 *src, Slot slot, bool opaque,
                              std::string *error) {
    const auto start = std::chrono::steady_clock::now();
    if (!dev || !src || !device_ || slot < left || slot >= black)
        return !Failed(E_INVALIDARG, "Capture arguments", error);
    D3DSURFACE_DESC desc{};
    if (Failed(src->GetDesc(&desc), "GetDesc", error))
        return false;
    if (desc.Width == 0 || desc.Height == 0 || desc.Width > 8192 || desc.Height > 8192)
        return !Failed(E_INVALIDARG, "Capture dimensions", error);
    if (desc.Format != D3DFMT_A8R8G8B8 && desc.Format != D3DFMT_X8R8G8B8)
        return !Failed(E_NOTIMPL, "VR requires a 32-bit A8R8G8B8/X8R8G8B8 game render target",
                       error);
    auto &buffer = readbacks_[slot];
    if (buffer.owner != dev || buffer.desc.Width != desc.Width ||
        buffer.desc.Height != desc.Height || buffer.desc.Format != desc.Format ||
        buffer.desc.MultiSampleType != desc.MultiSampleType) {
        buffer = {};
        buffer.owner = dev;
        buffer.desc = desc;
    }
    IDirect3DSurface9 *readable = src;
    if (desc.MultiSampleType != D3DMULTISAMPLE_NONE) {
        if (!buffer.resolve) {
            if (Failed(dev->CreateRenderTarget(desc.Width, desc.Height, desc.Format,
                                               D3DMULTISAMPLE_NONE, 0, FALSE, &buffer.resolve,
                                               nullptr),
                       "MSAA resolve allocation", error))
                return false;
            ++allocations_;
        }
        if (Failed(dev->StretchRect(src, nullptr, buffer.resolve.Get(), nullptr, D3DTEXF_NONE),
                   "MSAA resolve", error))
            return false;
        readable = buffer.resolve.Get();
    }
    if (!buffer.staging) {
        if (Failed(dev->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format,
                                                    D3DPOOL_SYSTEMMEM, &buffer.staging, nullptr),
                   "readback allocation", error))
            return false;
        ++allocations_;
    }
    const auto readback_start = std::chrono::steady_clock::now();
    if (Failed(dev->GetRenderTargetData(readable, buffer.staging.Get()), "D3D9 readback", error))
        return false;
    D3D11_TEXTURE2D_DESC td{};
    if (textures_[slot])
        textures_[slot]->GetDesc(&td);
    if (td.Width != desc.Width || td.Height != desc.Height) {
        textures_[slot].Reset();
        td = {};
        td.Width = desc.Width;
        td.Height = desc.Height;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        if (Failed(device_->CreateTexture2D(&td, nullptr, &textures_[slot]),
                   "VR texture allocation", error))
            return false;
    }
    D3DLOCKED_RECT locked{};
    const bool mask_alpha = opaque || desc.Format == D3DFMT_X8R8G8B8;
    if (Failed(buffer.staging->LockRect(&locked, nullptr, mask_alpha ? 0 : D3DLOCK_READONLY),
               "readback lock", error))
        return false;
    // Drivers may defer the GPU copy until LockRect; include that wait in readback.
    const auto upload_start = std::chrono::steady_clock::now();
    last_readback_ms_ =
        std::chrono::duration<double, std::milli>(upload_start - readback_start).count();
    // Upload directly from the pitched staging surface. UpdateSubresource copies
    // the data before returning; no extra full-image allocation/copy is needed.
    if (mask_alpha) {
        for (UINT y = 0; y < desc.Height; ++y) {
            auto *row = reinterpret_cast<uint32_t *>(static_cast<char *>(locked.pBits) +
                                                     static_cast<size_t>(y) * locked.Pitch);
            for (UINT x = 0; x < desc.Width; ++x)
                row[x] |= 0xFF000000U;
        }
    }
    context_->UpdateSubresource(textures_[slot].Get(), 0, nullptr, locked.pBits, locked.Pitch, 0);
    buffer.staging->UnlockRect();
    context_->Flush();
    last_upload_ms_ =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - upload_start)
            .count();
    last_transfer_ms_ =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return true;
}
} // namespace pal4::inject
