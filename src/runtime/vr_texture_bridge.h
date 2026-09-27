#pragma once
#include <array>
#include <d3d11.h>
#include <d3d9.h>
#include <filesystem>
#include <string>
#include <wrl/client.h>

namespace pal4::inject {
class VrTextureBridge {
  public:
    enum Slot { left, right, hud, theater, black, count };
    bool Initialize(int adapter_index, std::string *error);
    void Shutdown();
    // Call from the engine's pre-Reset resource-release seam and on shutdown.
    void ReleaseD3d9Resources();
    // Caller must end the D3D9 scene. Buffers are reused until dimensions change
    // or ReleaseD3d9Resources runs before Reset.
    bool Capture(IDirect3DDevice9 *device, IDirect3DSurface9 *source, Slot slot, bool opaque,
                 std::string *error);
    ID3D11Texture2D *Texture(Slot slot) const {
        return textures_[slot].Get();
    }
    double LastTransferMs() const {
        return last_transfer_ms_;
    }
    double LastReadbackMs() const {
        return last_readback_ms_;
    }
    double LastUploadMs() const {
        return last_upload_ms_;
    }
    uint64_t Allocations() const {
        return allocations_;
    }
    bool Mirror(IDirect3DDevice9 *device, IDirect3DSurface9 *source, IDirect3DSurface9 *desktop);
    bool SaveBmp(Slot slot, const std::filesystem::path &path, std::string *error);

  private:
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    std::array<Microsoft::WRL::ComPtr<ID3D11Texture2D>, count> textures_;
    struct Readback {
        IDirect3DDevice9 *owner{};
        D3DSURFACE_DESC desc{};
        Microsoft::WRL::ComPtr<IDirect3DSurface9> resolve, staging;
    };
    std::array<Readback, count> readbacks_;
    double last_transfer_ms_{};
    double last_readback_ms_{}, last_upload_ms_{};
    uint64_t allocations_{};
};
} // namespace pal4::inject
