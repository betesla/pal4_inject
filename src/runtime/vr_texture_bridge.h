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
    // Caller must end the D3D9 scene before invoking this function. No DEFAULT
    // pool D3D9 resources survive the call, so PAL4 can Reset at any later time.
    bool Capture(IDirect3DDevice9 *device, IDirect3DSurface9 *source, Slot slot, bool opaque,
                 std::string *error);
    ID3D11Texture2D *Texture(Slot slot) const {
        return textures_[slot].Get();
    }
    double LastTransferMs() const {
        return last_transfer_ms_;
    }
    bool SaveBmp(Slot slot, const std::filesystem::path &path, std::string *error);

  private:
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    std::array<Microsoft::WRL::ComPtr<ID3D11Texture2D>, count> textures_;
    double last_transfer_ms_{};
};
} // namespace pal4::inject
