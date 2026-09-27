#include "vr_gpu_bridge.h"
#include "pal4inject/ida_addresses.h"
#include <sstream>

namespace pal4::inject {
namespace {
PFN_Direct3DCreate9On12 factory{};
using NativeFactory = IDirect3D9 *(WINAPI *)(UINT);
NativeFactory native_factory{};
IDirect3D9 *WINAPI CreateOn12(UINT version) {
    D3D9ON12_ARGS args{};
    args.Enable9On12 = TRUE;
    auto *result = factory(version, &args, 1);
    return result ? result : native_factory(version);
}
bool Check(HRESULT hr, const char *operation, std::string *error) {
    if (SUCCEEDED(hr))
        return true;
    if (error) {
        std::ostringstream out;
        out << operation << " HRESULT=0x" << std::hex << static_cast<unsigned long>(hr);
        *error = out.str();
    }
    return false;
}
D3D12_RESOURCE_BARRIER Transition(ID3D12Resource *resource, D3D12_RESOURCE_STATES from,
                                  D3D12_RESOURCE_STATES to) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to};
    return b;
}
} // namespace
bool InstallVrD3d9On12(std::uintptr_t base, std::string *error) {
    HMODULE dll = GetModuleHandleW(L"d3d9.dll");
    if (!dll)
        return Check(E_NOINTERFACE, "D3D9 module unavailable", error);
    factory = reinterpret_cast<PFN_Direct3DCreate9On12>(GetProcAddress(dll, "Direct3DCreate9On12"));
    native_factory = reinterpret_cast<NativeFactory>(GetProcAddress(dll, "Direct3DCreate9"));
    if (!factory || !native_factory)
        return Check(E_NOINTERFACE, "D3D9On12 unavailable", error);
    auto **slot =
        reinterpret_cast<void **>(ida::ResolveRuntimeAddress(base, ida::kVrDirect3DCreate9Iat));
    if (*slot == reinterpret_cast<void *>(&CreateOn12))
        return true;
    if (*slot != reinterpret_cast<void *>(native_factory))
        return Check(E_FAIL, "Direct3DCreate9 import mismatch", error);
    DWORD protection{};
    if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protection))
        return Check(HRESULT_FROM_WIN32(GetLastError()), "Direct3DCreate9 import protection",
                     error);
    InterlockedExchangePointer(slot, reinterpret_cast<void *>(&CreateOn12));
    DWORD unused{};
    VirtualProtect(slot, sizeof(*slot), protection, &unused);
    return true;
}
VrGpuBridge::~VrGpuBridge() {
    Shutdown();
}
bool VrGpuBridge::Initialize(IDirect3DDevice9 *device, std::string *error) {
    if (device_)
        return true;
    if (!device ||
        !Check(device->QueryInterface(IID_PPV_ARGS(&interop_)), "D3D9On12 interop", error))
        return false;
    D3D12_COMMAND_QUEUE_DESC q{};
    if (!Check(interop_->GetD3D12Device(IID_PPV_ARGS(&device_)), "D3D12 device", error) ||
        !Check(device_->CreateCommandQueue(&q, IID_PPV_ARGS(&queue_)), "D3D12 queue", error) ||
        !Check(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)), "D3D12 fence",
               error)) {
        Shutdown();
        return false;
    }
    event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!event_) {
        Shutdown();
        return Check(E_FAIL, "D3D12 fence event", error);
    }
    return true;
}
bool VrGpuBridge::Wait(UINT64 value, std::string *error) {
    if (!value || fence_->GetCompletedValue() >= value)
        return true;
    return Check(fence_->SetEventOnCompletion(value, event_), "D3D12 fence completion", error) &&
           Check(WaitForSingleObject(event_, 5000) == WAIT_OBJECT_0 ? S_OK : E_FAIL,
                 "D3D12 fence wait", error);
}
bool VrGpuBridge::Capture(IDirect3DDevice9 *device, IDirect3DSurface9 *source, int eye,
                          std::string *error) {
    if (!device_ || !source || eye < 0 || eye > 1)
        return Check(E_INVALIDARG, "GPU capture", error);
    if (eye == 0)
        ring_ = (ring_ + 1) % frames_.size();
    auto &f = frames_[ring_][eye];
    if (!Wait(f.completed, error))
        return false;
    D3DSURFACE_DESC desc{}, old{};
    if (!Check(source->GetDesc(&desc), "GPU source description", error))
        return false;
    if (desc.Format != D3DFMT_A8R8G8B8 && desc.Format != D3DFMT_X8R8G8B8)
        return Check(E_NOTIMPL, "GPU source format", error);
    auto &resolved = resolved_[eye];
    if (resolved)
        resolved->GetDesc(&old);
    if (old.Width != desc.Width || old.Height != desc.Height || old.Format != desc.Format)
        resolved.Reset();
    if (!resolved &&
        !Check(device->CreateRenderTarget(desc.Width, desc.Height, desc.Format, D3DMULTISAMPLE_NONE,
                                          0, FALSE, &resolved, nullptr),
               "GPU resolve target", error))
        return false;
    if (!Check(device->StretchRect(source, nullptr, resolved.Get(), nullptr, D3DTEXF_NONE),
               "GPU resolve", error))
        return false;
    // Prepare everything that may fail before checking out the native resource.
    auto td = f.texture ? f.texture->GetDesc() : D3D12_RESOURCE_DESC{};
    const DXGI_FORMAT format =
        desc.Format == D3DFMT_A8R8G8B8 ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_B8G8R8X8_UNORM;
    if (td.Width != desc.Width || td.Height != desc.Height || td.Format != format) {
        f.texture.Reset();
        td = {};
        td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        td.Width = desc.Width;
        td.Height = desc.Height;
        td.DepthOrArraySize = 1;
        td.MipLevels = 1;
        td.SampleDesc.Count = 1;
        td.Format = format;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        if (!Check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_SHARED, &td,
                                                    D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                    IID_PPV_ARGS(&f.texture)),
                   "GPU eye texture", error))
            return false;
    }
    if (!f.allocator || !f.list) {
        f.list.Reset();
        f.allocator.Reset();
        if (!Check(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                   IID_PPV_ARGS(&f.allocator)),
                   "GPU allocator", error) ||
            !Check(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, f.allocator.Get(),
                                              nullptr, IID_PPV_ARGS(&f.list)),
                   "GPU list", error))
            return false;
    } else {
        if (!Check(f.allocator->Reset(), "GPU allocator reset", error) ||
            !Check(f.list->Reset(f.allocator.Get(), nullptr), "GPU list reset", error))
            return false;
    }
    Ptr<ID3D12Resource> native;
    if (!Check(
            interop_->UnwrapUnderlyingResource(resolved.Get(), queue_.Get(), IID_PPV_ARGS(&native)),
            "GPU unwrap", error)) {
        f.list->Close();
        return false;
    }
    D3D12_RESOURCE_BARRIER before[]{
        Transition(native.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE),
        Transition(f.texture.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST)};
    f.list->ResourceBarrier(2, before);
    f.list->CopyResource(f.texture.Get(), native.Get());
    D3D12_RESOURCE_BARRIER after[]{
        Transition(native.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON),
        Transition(f.texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON)};
    f.list->ResourceBarrier(2, after);
    if (!Check(f.list->Close(), "GPU list close", error)) {
        interop_->ReturnUnderlyingResource(resolved.Get(), 0, nullptr, nullptr);
        return false;
    }
    ID3D12CommandList *lists[]{f.list.Get()};
    queue_->ExecuteCommandLists(1, lists);
    UINT64 value = ++serial_;
    HRESULT signaled = queue_->Signal(fence_.Get(), value);
    ID3D12Fence *fences[]{fence_.Get()};
    HRESULT returned = interop_->ReturnUnderlyingResource(
        resolved.Get(), SUCCEEDED(signaled) ? 1 : 0, SUCCEEDED(signaled) ? &value : nullptr,
        SUCCEEDED(signaled) ? fences : nullptr);
    f.completed = value;
    f.data = {f.texture.Get(), queue_.Get(), 0};
    return Check(signaled, "GPU signal", error) && Check(returned, "GPU return", error);
}
vr::D3D12TextureData_t *VrGpuBridge::Texture(int eye) {
    return &frames_[ring_][eye].data;
}
bool VrGpuBridge::FinishSubmission(std::string *error) {
    const auto value = ++serial_;
    if (!Check(queue_->Signal(fence_.Get(), value), "GPU submit fence", error))
        return false;
    for (auto &frame : frames_[ring_])
        frame.completed = value;
    return true;
}
void VrGpuBridge::ReleaseD3d9Resources() {
    for (auto &r : resolved_)
        r.Reset();
}
void VrGpuBridge::Shutdown() {
    if (queue_ && fence_) {
        const auto value = ++serial_;
        if (SUCCEEDED(queue_->Signal(fence_.Get(), value)))
            Wait(value, nullptr);
    }
    ReleaseD3d9Resources();
    for (auto &pair : frames_)
        for (auto &f : pair)
            f = {};
    fence_.Reset();
    queue_.Reset();
    device_.Reset();
    interop_.Reset();
    if (event_)
        CloseHandle(event_);
    event_ = nullptr;
    serial_ = 0;
    ring_ = 2;
}
} // namespace pal4::inject
