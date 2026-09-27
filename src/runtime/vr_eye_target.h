#pragma once
#include <cstdint>
#include <d3d9.h>
#include <string>
#include <wrl/client.h>

namespace pal4::inject {
struct VrEyeSize {
    uint32_t width{}, height{};
};
VrEyeSize ChooseVrEyeSize(uint32_t width, uint32_t height, float scale, uint32_t limit);
// Scoped to one world draw: no DEFAULT-pool resources survive into a Reset.
class VrEyeTarget {
  public:
    bool Create(IDirect3DDevice9 *device, uint32_t width, uint32_t height, float scale,
                int requested_samples, std::string *error);
    bool BindAndClear(IDirect3DDevice9 *device, D3DCOLOR color);
    IDirect3DSurface9 *Surface() const {
        return color_.Get();
    }
    VrEyeSize Size() const {
        return size_;
    }
    int Samples() const {
        return samples_;
    }

  private:
    Microsoft::WRL::ComPtr<IDirect3DSurface9> color_, depth_;
    VrEyeSize size_{};
    int samples_{};
};
} // namespace pal4::inject
