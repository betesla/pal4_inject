#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <d3d9.h>
#include <d3d9on12.h>

#include <filesystem>
#include <mutex>
#include <string_view>

#include "pal4inject/runtime_paths.h"

namespace {
using StartHost = BOOL (WINAPI*)(HMODULE);
using Factory = IDirect3D9* (WINAPI*)(UINT);
using FactoryEx = HRESULT (WINAPI*)(UINT, IDirect3D9Ex**);
using FactoryOn12 = IDirect3D9* (WINAPI*)(UINT, D3D9ON12_ARGS*, UINT);
using FactoryOn12Ex = HRESULT (WINAPI*)(UINT, D3D9ON12_ARGS*, UINT, IDirect3D9Ex**);
HMODULE g_host = nullptr;

HMODULE SystemD3d9() noexcept {
    static HMODULE handle = []() noexcept -> HMODULE {
        wchar_t directory[MAX_PATH]{};
        const UINT units = GetSystemDirectoryW(directory, MAX_PATH);
        if (!units || units + 10 >= MAX_PATH) {
            return nullptr;
        }
        constexpr wchar_t name[] = L"\\d3d9.dll";
        for (unsigned index = 0; index < _countof(name); ++index) {
            directory[units + index] = name[index];
        }
        return LoadLibraryExW(directory, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    }();
    return handle;
}

template<class Function>
Function SystemFunction(const char* name) noexcept {
    const auto real = SystemD3d9();
    return real ? reinterpret_cast<Function>(GetProcAddress(real, name)) : nullptr;
}

void StartHostOnce() noexcept {
    static std::once_flag once;
    try {
        std::call_once(once, [] {
            wchar_t path[32768]{};
            const auto count = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
            if (!count || count >= std::size(path) || !SystemD3d9()) {
                return;
            }
            const std::filesystem::path executable(std::wstring_view(path, count));
            const auto leaf = executable.filename();
            if (_wcsicmp(leaf.c_str(), L"PAL4.exe") && _wcsicmp(leaf.c_str(), L"PAL4-LAA.exe")) return;
            const auto root = executable.parent_path();
            const auto dll = root / pal4::inject::kModDataDirectoryName / L"modhost.dll";
            const auto host = LoadLibraryExW(dll.c_str(), nullptr,
                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!host) {
                return;
            }
            const auto start = reinterpret_cast<StartHost>(GetProcAddress(host, "Pal4StartModHost"));
            if (!start || !start(SystemD3d9())) {
                FreeLibrary(host);
                return;
            }
            g_host = host;
        });
    } catch (...) {}
}
}  // namespace

extern "C" IDirect3D9* WINAPI ProxyDirect3DCreate9(UINT sdk) {
    StartHostOnce();
    using SelectedFactory = IDirect3D9* (WINAPI*)(UINT);
    const auto factory = g_host
        ? reinterpret_cast<SelectedFactory>(GetProcAddress(g_host, "Pal4ModCreateD3D9")) : nullptr;
    if (factory) {
        if (auto* device = factory(sdk)) {
            return device;
        }
    }
    const auto native = SystemFunction<Factory>("Direct3DCreate9");
    return native ? native(sdk) : nullptr;
}

extern "C" HRESULT WINAPI ProxyDirect3DCreate9Ex(UINT sdk, IDirect3D9Ex** result) {
    StartHostOnce();
    const auto function = SystemFunction<FactoryEx>("Direct3DCreate9Ex");
    if (!function && result) {
        *result = nullptr;
    }
    return function ? function(sdk, result) : D3DERR_NOTAVAILABLE;
}

extern "C" IDirect3D9* WINAPI ProxyDirect3DCreate9On12(UINT sdk, D3D9ON12_ARGS* args, UINT count) {
    StartHostOnce();
    const auto function = SystemFunction<FactoryOn12>("Direct3DCreate9On12");
    return function ? function(sdk, args, count) : nullptr;
}

extern "C" HRESULT WINAPI ProxyDirect3DCreate9On12Ex(UINT sdk, D3D9ON12_ARGS* args, UINT count, IDirect3D9Ex** result) {
    StartHostOnce();
    const auto function = SystemFunction<FactoryOn12Ex>("Direct3DCreate9On12Ex");
    if (!function && result) {
        *result = nullptr;
    }
    return function ? function(sdk, args, count, result) : D3DERR_NOTAVAILABLE;
}

extern "C" int WINAPI ProxyPerfBegin(D3DCOLOR color, LPCWSTR label) {
    const auto function = SystemFunction<int (WINAPI*)(D3DCOLOR, LPCWSTR)>("D3DPERF_BeginEvent");
    return function ? function(color, label) : -1;
}
extern "C" int WINAPI ProxyPerfEnd() {
    const auto function = SystemFunction<int (WINAPI*)()>("D3DPERF_EndEvent");
    return function ? function() : -1;
}
extern "C" DWORD WINAPI ProxyPerfStatus() {
    const auto function = SystemFunction<DWORD (WINAPI*)()>("D3DPERF_GetStatus");
    return function ? function() : 0;
}
extern "C" BOOL WINAPI ProxyPerfRepeat() {
    const auto function = SystemFunction<BOOL (WINAPI*)()>("D3DPERF_QueryRepeatFrame");
    return function ? function() : FALSE;
}
extern "C" void WINAPI ProxyPerfMarker(D3DCOLOR color, LPCWSTR label) {
    if (const auto function = SystemFunction<void (WINAPI*)(D3DCOLOR, LPCWSTR)>("D3DPERF_SetMarker")) {
        function(color, label);
    }
}
extern "C" void WINAPI ProxyPerfOptions(DWORD options) {
    if (const auto function = SystemFunction<void (WINAPI*)(DWORD)>("D3DPERF_SetOptions")) {
        function(options);
    }
}
extern "C" void WINAPI ProxyPerfRegion(D3DCOLOR color, LPCWSTR label) {
    if (const auto function = SystemFunction<void (WINAPI*)(D3DCOLOR, LPCWSTR)>("D3DPERF_SetRegion")) {
        function(color, label);
    }
}
