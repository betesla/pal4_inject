#pragma once
#include <array>
#include <d3d9.h>
#include <d3d9on12.h>
#include <openvr.h>
#include <string>
#include <wrl/client.h>

namespace pal4::inject {
// Installed once during bootstrap, before the game's first Direct3DCreate9.
bool InstallVrD3d9On12(std::uintptr_t module_base, std::string *error);
class VrGpuBridge {
  public:
    ~VrGpuBridge();
    bool Initialize(IDirect3DDevice9 *device, std::string *error);
    bool Capture(IDirect3DDevice9 *device, IDirect3DSurface9 *source, int eye, std::string *error);
    vr::D3D12TextureData_t *Texture(int eye);
    IDirect3DSurface9 *MirrorSurface() const {
        return resolved_[1].Get();
    }
    bool FinishSubmission(std::string *error);
    void ReleaseD3d9Resources();
    void Shutdown(); // OpenVR must shut down first.
  private:
    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    struct Frame {
        Ptr<ID3D12CommandAllocator> allocator;
        Ptr<ID3D12GraphicsCommandList> list;
        Ptr<ID3D12Resource> texture;
        vr::D3D12TextureData_t data{};
        UINT64 completed{};
    };
    bool Wait(UINT64 value, std::string *error);
    Ptr<IDirect3DDevice9On12> interop_;
    Ptr<ID3D12Device> device_;
    Ptr<ID3D12CommandQueue> queue_;
    Ptr<ID3D12Fence> fence_;
    HANDLE event_{};
    UINT64 serial_{};
    unsigned ring_{2};
    std::array<std::array<Frame, 2>, 3> frames_;
    std::array<Ptr<IDirect3DSurface9>, 2> resolved_;
};
} // namespace pal4::inject
