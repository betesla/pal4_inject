#include "imgui_host.h"

#include <d3d9.h>
#include <dwmapi.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <vector>
#include "launcher_resources.h"
#include "pal4inject/sdl_gamepad.h"

#include "imgui.h"
#include "imgui_impl_dx9.h"
#include "imgui_impl_win32.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(
    HWND hwnd,
    UINT message,
    WPARAM wparam,
    LPARAM lparam);

namespace pal4::inject::launcher {
namespace {

HMODULE g_system_d3d9 = nullptr;
IDirect3D9* g_d3d = nullptr;
IDirect3DDevice9* g_device = nullptr;
bool g_device_lost = false;
UINT g_resize_width = 0;
UINT g_resize_height = 0;
D3DPRESENT_PARAMETERS g_present_parameters{};
float g_dpi_scale = 1.0F;

class ComApartment {
public:
    ComApartment() : status_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}
    ~ComApartment() { if (SUCCEEDED(status_)) CoUninitialize(); }
    bool Available() const { return SUCCEEDED(status_) || status_ == RPC_E_CHANGED_MODE; }

private:
    HRESULT status_;
};

Microsoft::WRL::ComPtr<IDirect3DTexture9> ReadImageTexture(
    BYTE* bytes, DWORD size, const RECT* region, unsigned* image_width = nullptr, unsigned* image_height = nullptr) {
    if (!g_device || !bytes || !size) return {};
    ComApartment apartment;
    if (!apartment.Available()) return {};
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                IID_PPV_ARGS(factory.GetAddressOf()))) ||
        FAILED(factory->CreateStream(stream.GetAddressOf())) ||
        FAILED(stream->InitializeFromMemory(bytes, size)) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(), &GUID_VendorMicrosoft,
                WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf())) ||
        FAILED(decoder->GetFrame(0, frame.GetAddressOf()))) return {};

    UINT width = 0;
    UINT height = 0;
    if (FAILED(frame->GetSize(&width, &height)) || !width || !height) return {};
    if (!region) {
        constexpr UINT max_mod_image_side = 2048;
        GUID format{};
        if (width > max_mod_image_side || height > max_mod_image_side ||
            FAILED(decoder->GetContainerFormat(&format)) ||
            (!IsEqualGUID(format, GUID_ContainerFormatPng) && !IsEqualGUID(format, GUID_ContainerFormatJpeg))) return {};
    }
    if (FAILED(factory->CreateFormatConverter(converter.GetAddressOf())) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA,
                WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) return {};

    const WICRect clip = region ? WICRect{static_cast<INT>(region->left), static_cast<INT>(region->top),
        static_cast<INT>(region->right - region->left), static_cast<INT>(region->bottom - region->top)}
        : WICRect{0, 0, static_cast<INT>(width), static_cast<INT>(height)};
    if (region && (clip.X < 0 || clip.Y < 0 || clip.Width <= 0 || clip.Height <= 0 ||
        static_cast<UINT>(region->right) > width || static_cast<UINT>(region->bottom) > height)) return {};

    ComPtr<IDirect3DTexture9> texture;
    D3DLOCKED_RECT lock{};
    if (FAILED(g_device->CreateTexture(static_cast<UINT>(clip.Width), static_cast<UINT>(clip.Height), 1,
                0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, texture.GetAddressOf(), nullptr)) ||
        FAILED(texture->LockRect(0, &lock, nullptr, 0))) return {};
    const auto stride = static_cast<UINT>(lock.Pitch);
    const auto copied = converter->CopyPixels(&clip, stride, stride * static_cast<UINT>(clip.Height),
        static_cast<BYTE*>(lock.pBits));
    texture->UnlockRect(0);
    if (FAILED(copied)) return {};
    if (image_width) *image_width = static_cast<unsigned>(clip.Width);
    if (image_height) *image_height = static_cast<unsigned>(clip.Height);
    return texture;
}

Microsoft::WRL::ComPtr<IDirect3DTexture9> ReadImageTexture(const ImGuiImageResource& image_resource) {
    const auto module = GetModuleHandleW(nullptr);
    constexpr WORD raw_resource = 10;  // RT_RCDATA used with FindResourceW.
    const auto resource = FindResourceW(module, MAKEINTRESOURCEW(image_resource.id), MAKEINTRESOURCEW(raw_resource));
    if (!resource) return {};
    auto* bytes = static_cast<BYTE*>(LockResource(LoadResource(module, resource)));
    return ReadImageTexture(bytes, SizeofResource(module, resource), &image_resource.region);
}
struct LauncherGamepad {
    SdlGamepad device;
    ULONGLONG next_probe = 0;
};

void UpdateLauncherGamepad(LauncherGamepad& gamepad, const bool focused) {
    auto& io = ImGui::GetIO();
    XINPUT_STATE state{};
    bool connected = false;
    if (focused) {
        const auto now = GetTickCount64();
        if (now >= gamepad.next_probe) {
            connected = gamepad.device.Read(&state);
            gamepad.next_probe = connected ? 0 : now + 250;
        }
    }
    if (connected) io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    else io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;
    const auto buttons = focused && connected ? state.Gamepad.wButtons : 0;
    const auto key = [&](ImGuiKey k, WORD mask) { io.AddKeyEvent(k, (buttons & mask) != 0); };
    key(ImGuiKey_GamepadStart, XINPUT_GAMEPAD_START);
    key(ImGuiKey_GamepadBack, XINPUT_GAMEPAD_BACK);
    key(ImGuiKey_GamepadFaceDown, XINPUT_GAMEPAD_A);
    key(ImGuiKey_GamepadFaceRight, XINPUT_GAMEPAD_B);
    key(ImGuiKey_GamepadFaceLeft, XINPUT_GAMEPAD_X);
    key(ImGuiKey_GamepadFaceUp, XINPUT_GAMEPAD_Y);
    key(ImGuiKey_GamepadDpadLeft, XINPUT_GAMEPAD_DPAD_LEFT);
    key(ImGuiKey_GamepadDpadRight, XINPUT_GAMEPAD_DPAD_RIGHT);
    key(ImGuiKey_GamepadDpadUp, XINPUT_GAMEPAD_DPAD_UP);
    key(ImGuiKey_GamepadDpadDown, XINPUT_GAMEPAD_DPAD_DOWN);
    key(ImGuiKey_GamepadL1, XINPUT_GAMEPAD_LEFT_SHOULDER);
    key(ImGuiKey_GamepadR1, XINPUT_GAMEPAD_RIGHT_SHOULDER);
    key(ImGuiKey_GamepadL3, XINPUT_GAMEPAD_LEFT_THUMB);
    key(ImGuiKey_GamepadR3, XINPUT_GAMEPAD_RIGHT_THUMB);
    const auto analog = [&](ImGuiKey k, float value) {
        value = focused && connected ? std::clamp(value, 0.0F, 1.0F) : 0.0F;
        io.AddKeyAnalogEvent(k, value > 0.10F, value);
    };
    analog(ImGuiKey_GamepadL2, (state.Gamepad.bLeftTrigger - XINPUT_GAMEPAD_TRIGGER_THRESHOLD) / float(255 - XINPUT_GAMEPAD_TRIGGER_THRESHOLD));
    analog(ImGuiKey_GamepadR2, (state.Gamepad.bRightTrigger - XINPUT_GAMEPAD_TRIGGER_THRESHOLD) / float(255 - XINPUT_GAMEPAD_TRIGGER_THRESHOLD));
    const auto stick = [&](ImGuiKey negative, ImGuiKey positive, SHORT value, int deadzone) {
        analog(negative, (-float(value) - deadzone) / (32768.0F - deadzone));
        analog(positive, (float(value) - deadzone) / (32767.0F - deadzone));
    };
    stick(ImGuiKey_GamepadLStickLeft, ImGuiKey_GamepadLStickRight, state.Gamepad.sThumbLX, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
    stick(ImGuiKey_GamepadLStickDown, ImGuiKey_GamepadLStickUp, state.Gamepad.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
    stick(ImGuiKey_GamepadRStickLeft, ImGuiKey_GamepadRStickRight, state.Gamepad.sThumbRX, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
    stick(ImGuiKey_GamepadRStickDown, ImGuiKey_GamepadRStickUp, state.Gamepad.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
}

void CleanupDevice() {
    if (g_device) {
        g_device->Release();
        g_device = nullptr;
    }
    if (g_d3d) {
        g_d3d->Release();
        g_d3d = nullptr;
    }
    if (g_system_d3d9) {
        FreeLibrary(g_system_d3d9);
        g_system_d3d9 = nullptr;
    }
}

bool CreateDevice(const HWND hwnd) {
    // The manager can reside beside the game's d3d9 proxy. Its own UI always
    // uses Windows' Direct3D library and never starts the game's mod host.
    std::array<wchar_t, MAX_PATH> system_directory{};
    const UINT length = GetSystemDirectoryW(system_directory.data(),
                                            static_cast<UINT>(system_directory.size()));
    if (!length || length >= system_directory.size()) {
        return false;
    }
    const auto library = std::filesystem::path(system_directory.data()) / L"d3d9.dll";
    g_system_d3d9 = LoadLibraryExW(library.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!g_system_d3d9) {
        return false;
    }
    using CreateDirect3DFn = IDirect3D9* (WINAPI*)(UINT);
    const auto create = reinterpret_cast<CreateDirect3DFn>(
        GetProcAddress(g_system_d3d9, "Direct3DCreate9"));
    g_d3d = create ? create(D3D_SDK_VERSION) : nullptr;
    if (!g_d3d) {
        return false;
    }
    g_present_parameters = {};
    g_present_parameters.Windowed = TRUE;
    g_present_parameters.SwapEffect = D3DSWAPEFFECT_DISCARD;
    g_present_parameters.BackBufferFormat = D3DFMT_UNKNOWN;
    g_present_parameters.EnableAutoDepthStencil = TRUE;
    g_present_parameters.AutoDepthStencilFormat = D3DFMT_D16;
    g_present_parameters.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    HRESULT result = g_d3d->CreateDevice(
        D3DADAPTER_DEFAULT,
        D3DDEVTYPE_HAL,
        hwnd,
        D3DCREATE_HARDWARE_VERTEXPROCESSING,
        &g_present_parameters,
        &g_device);
    if (FAILED(result)) {
        result = g_d3d->CreateDevice(
            D3DADAPTER_DEFAULT,
            D3DDEVTYPE_HAL,
            hwnd,
            D3DCREATE_SOFTWARE_VERTEXPROCESSING,
            &g_present_parameters,
            &g_device);
    }
    return SUCCEEDED(result);
}

bool ResetDevice() {
    ImGui_ImplDX9_InvalidateDeviceObjects();
    const HRESULT result = g_device->Reset(&g_present_parameters);
    if (FAILED(result)) {
        return false;
    }
    ImGui_ImplDX9_CreateDeviceObjects();
    return true;
}

LRESULT WINAPI HostWindowProc(
    const HWND hwnd,
    const UINT message,
    const WPARAM wparam,
    const LPARAM lparam) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, message, wparam, lparam)) {
        return TRUE;
    }
    switch (message) {
    case WM_SIZE:
        if (wparam != SIZE_MINIMIZED) {
            g_resize_width = LOWORD(lparam);
            g_resize_height = HIWORD(lparam);
        }
        return 0;
    case WM_SYSCOMMAND:
        if ((wparam & 0xFFF0U) == SC_KEYMENU) {
            return 0;
        }
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

ImVec4 Tint(unsigned rgb, float alpha = 1.0F) {
    constexpr float channel = 1.0F / 255.0F;
    return {static_cast<float>((rgb >> 16) & 0xff) * channel,
            static_cast<float>((rgb >> 8) & 0xff) * channel,
            static_cast<float>(rgb & 0xff) * channel, alpha};
}

void ConfigureStyle(const float dpi_scale) {
    ImGui::StyleColorsDark();
    auto& style = ImGui::GetStyle();
    style.WindowRounding = 12.0F;
    style.ChildRounding = 11.0F;
    style.FrameRounding = 7.0F;
    style.PopupRounding = 9.0F;
    style.TabRounding = 7.0F;
    style.ScrollbarRounding = 7.0F;
    style.WindowPadding = {18.0F, 16.0F};
    style.FramePadding = {10.0F, 7.0F};
    style.ItemSpacing = {10.0F, 9.0F};
    style.CellPadding = {8.0F, 3.0F};
    style.FrameBorderSize = 1.0F;
    auto* const colors = style.Colors;
    colors[ImGuiCol_Text] = Tint(0xf3f1ee);
    colors[ImGuiCol_TextDisabled] = Tint(0xa8a7ae);
    colors[ImGuiCol_TextLink] = Tint(0xd8c098);
    colors[ImGuiCol_WindowBg] = Tint(0x1a1a1d, 0.30F);
    colors[ImGuiCol_ChildBg] = Tint(0x202024, 0.93F);
    colors[ImGuiCol_PopupBg] = Tint(0x252529);
    colors[ImGuiCol_Border] = Tint(0x68676a, 0.58F);
    colors[ImGuiCol_Separator] = Tint(0x636268, 0.55F);
    colors[ImGuiCol_FrameBg] = Tint(0x303034);
    colors[ImGuiCol_FrameBgHovered] = Tint(0x434247);
    colors[ImGuiCol_FrameBgActive] = Tint(0x514e55);
    colors[ImGuiCol_Header] = Tint(0x3c3a40);
    colors[ImGuiCol_HeaderHovered] = Tint(0x47454a);
    colors[ImGuiCol_HeaderActive] = Tint(0x505056);
    colors[ImGuiCol_Button] = Tint(0x353438);
    colors[ImGuiCol_ButtonHovered] = Tint(0x48464a);
    colors[ImGuiCol_ButtonActive] = Tint(0x525055);
    colors[ImGuiCol_CheckMark] = Tint(0xe7ca99);
    colors[ImGuiCol_SliderGrab] = Tint(0xd3b68b);
    colors[ImGuiCol_SliderGrabActive] = Tint(0xf0d4a5);
    colors[ImGuiCol_Tab] = Tint(0x262629);
    colors[ImGuiCol_TabHovered] = Tint(0x403e43);
    colors[ImGuiCol_TabSelected] = Tint(0x39373d);
    colors[ImGuiCol_TabSelectedOverline] = Tint(0xd0b68f);
    colors[ImGuiCol_TabDimmed] = Tint(0x252529);
    colors[ImGuiCol_TabDimmedSelected] = Tint(0x333236);
    colors[ImGuiCol_TabDimmedSelectedOverline] = Tint(0xa59175);
    colors[ImGuiCol_TableHeaderBg] = Tint(0x333236);
    colors[ImGuiCol_TableBorderStrong] = Tint(0x48474c);
    colors[ImGuiCol_TableBorderLight] = Tint(0x38383c);
    colors[ImGuiCol_TableRowBgAlt] = Tint(0x2a292d);
    colors[ImGuiCol_TextSelectedBg] = Tint(0x7e7199, 0.46F);
    colors[ImGuiCol_NavCursor] = Tint(0xc1b2ed);
    colors[ImGuiCol_TitleBg] = Tint(0x222225);
    colors[ImGuiCol_TitleBgActive] = Tint(0x333236);
    colors[ImGuiCol_TitleBgCollapsed] = Tint(0x222225);
    colors[ImGuiCol_ScrollbarBg] = Tint(0x1b1b1d, 0.72F);
    colors[ImGuiCol_ScrollbarGrab] = Tint(0x535257);
    colors[ImGuiCol_ScrollbarGrabHovered] = Tint(0x67656a);
    colors[ImGuiCol_ScrollbarGrabActive] = Tint(0x78767c);
    colors[ImGuiCol_ModalWindowDimBg] = Tint(0x111113, 0.67F);
    style.ScaleAllSizes(dpi_scale);
    style.FontScaleDpi = dpi_scale;
}

void ConfigureWindowChrome(HWND hwnd) {
    constexpr BOOL dark_title = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark_title, sizeof(dark_title));
    constexpr COLORREF caption = RGB(35, 35, 38);
    constexpr COLORREF text = RGB(237, 232, 225);
    constexpr COLORREF border = RGB(70, 69, 72);
    DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
    DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR, &text, sizeof(text));
    DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &border, sizeof(border));
}

void DrawLauncherBackdrop() {
    const ImGuiViewport* const viewport = ImGui::GetMainViewport();
    auto* const draw = ImGui::GetBackgroundDrawList();
    const ImVec2 origin = viewport->Pos;
    const ImVec2 limit{origin.x + viewport->Size.x, origin.y + viewport->Size.y};
    draw->AddRectFilledMultiColor(origin, limit, IM_COL32(52, 51, 54, 255),
        IM_COL32(34, 34, 37, 255), IM_COL32(16, 16, 18, 255), IM_COL32(26, 26, 28, 255));
    for (int stripe = 0; stripe < 8; ++stripe) {
        const float offset = static_cast<float>(stripe) * 17.0F;
        draw->AddLine({limit.x - viewport->Size.x * 0.38F + offset, origin.y},
            {limit.x + offset, origin.y + viewport->Size.y * 0.56F},
            IM_COL32(239, 228, 218, 12), 1.0F);
    }
}

void LoadLauncherFont(ImGuiIO& io) {
    constexpr const char* kChineseFontCandidates[] = {
        "C:\\Windows\\Fonts\\msyh.ttc",
        "C:\\Windows\\Fonts\\msyh.ttf",
        "C:\\Windows\\Fonts\\simhei.ttf",
        "C:\\Windows\\Fonts\\simsun.ttc",
    };
    for (const char* const path : kChineseFontCandidates) {
        const DWORD attributes = GetFileAttributesA(path);
        if (attributes == INVALID_FILE_ATTRIBUTES ||
            (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            continue;
        }
        if (io.Fonts->AddFontFromFileTTF(
                path,
                18.0F,
                nullptr,
                io.Fonts->GetGlyphRangesChineseFull())) {
            return;
        }
    }
    io.Fonts->AddFontDefault();
}

}  // namespace

float ImGuiHostDpiScale() {
    return g_dpi_scale;
}

void ImGuiImage::ReleaseTexture::operator()(void* value) const noexcept {
    static_cast<IDirect3DTexture9*>(value)->Release();
}

ImGuiImage LoadModSupportImage(std::string_view bytes) {
    if (bytes.size() > 2 * 1024 * 1024 ||
        (!bytes.starts_with("\x89PNG\r\n\x1a\n") && !bytes.starts_with("\xff\xd8\xff"))) return {};
    ImGuiImage image;
    auto texture = ReadImageTexture(reinterpret_cast<BYTE*>(const_cast<char*>(bytes.data())),
        static_cast<DWORD>(bytes.size()), nullptr, &image.width, &image.height);
    image.texture.reset(texture.Detach());
    return image;
}

bool RunImGuiHost(
    const wchar_t* const title,
    const int client_width,
    const int client_height,
    const std::span<const ImGuiImageResource> image_resources,
    const ImGuiFrameCallback frame_callback,
    void* const context,
    void (*const release_images)(),
    std::wstring* const error) {
    if (!frame_callback) {
        if (error) {
            *error = L"ImGui frame callback is null.";
        }
        return false;
    }

    ImGui_ImplWin32_EnableDpiAwareness();
    const HMONITOR primary_monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    const float dpi_scale = ImGui_ImplWin32_GetDpiScaleForMonitor(primary_monitor);
    g_dpi_scale = dpi_scale;
    const auto module = GetModuleHandleW(nullptr);
    const auto icon = LoadIconW(module, MAKEINTRESOURCEW(IDI_PAL4_INJECT_ICON));
    WNDCLASSEXW window_class{
        sizeof(WNDCLASSEXW),
        CS_CLASSDC,
        &HostWindowProc,
        0,
        0,
        module,
        icon,
        nullptr,
        nullptr,
        nullptr,
        L"PAL4InjectImGuiLauncher",
        icon,
    };
    RegisterClassExW(&window_class);

    // The process is DPI aware, so CreateWindowW takes physical pixels. The
    // fonts and style are scaled by dpi_scale inside ImGui, which means the
    // initial client area must be scaled by the same factor or the layout is
    // squeezed on desktops using Windows display scaling.
    MONITORINFO monitor_info{};
    monitor_info.cbSize = sizeof(monitor_info);
    RECT work_area{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (GetMonitorInfoW(primary_monitor, &monitor_info)) {
        work_area = monitor_info.rcWork;
    }
    RECT window_rect{0, 0,
        static_cast<LONG>(std::lround(static_cast<double>(client_width) * dpi_scale)),
        static_cast<LONG>(std::lround(static_cast<double>(client_height) * dpi_scale))};
    using AdjustWindowRectExForDpiFn = BOOL (WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    const auto adjust_for_dpi = reinterpret_cast<AdjustWindowRectExForDpiFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi"));
    if (adjust_for_dpi) {
        adjust_for_dpi(&window_rect, WS_OVERLAPPEDWINDOW, FALSE, 0,
            static_cast<UINT>(std::lround(dpi_scale * 96.0F)));
    } else {
        AdjustWindowRect(&window_rect, WS_OVERLAPPEDWINDOW, FALSE);
    }
    const int work_width = work_area.right - work_area.left;
    const int work_height = work_area.bottom - work_area.top;
    const int width = (std::min)(static_cast<int>(window_rect.right - window_rect.left), work_width);
    const int height = (std::min)(static_cast<int>(window_rect.bottom - window_rect.top), work_height);
    const HWND hwnd = CreateWindowW(
        window_class.lpszClassName,
        title,
        WS_OVERLAPPEDWINDOW,
        work_area.left + (work_width - width) / 2,
        work_area.top + (work_height - height) / 2,
        width,
        height,
        nullptr,
        nullptr,
        window_class.hInstance,
        nullptr);
    if (!hwnd || !CreateDevice(hwnd)) {
        CleanupDevice();
        if (hwnd) {
            DestroyWindow(hwnd);
        }
        UnregisterClassW(window_class.lpszClassName, window_class.hInstance);
        if (error) {
            *error = L"无法初始化启动器的 DirectX 9 界面。";
        }
        return false;
    }

    ConfigureWindowChrome(hwnd);
    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.ConfigFlags |=
        ImGuiConfigFlags_NavEnableKeyboard |
        ImGuiConfigFlags_NavEnableGamepad;
    io.IniFilename = nullptr;
    ConfigureStyle(dpi_scale);
    LoadLauncherFont(io);
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX9_Init(g_device);
    std::vector<Microsoft::WRL::ComPtr<IDirect3DTexture9>> textures(image_resources.size());
    std::vector<void*> images(image_resources.size());
    for (std::size_t i = 0; i < image_resources.size(); ++i) {
        textures[i] = ReadImageTexture(image_resources[i]);
        images[i] = textures[i].Get();
    }

    // SdlGamepad explicitly polls after pumping events. Disable SDL's
    // automatic joystick poll for this launcher process.
    SDL_SetHintWithPriority(SDL_HINT_AUTO_UPDATE_JOYSTICKS, "0", SDL_HINT_OVERRIDE);
    LauncherGamepad gamepad;
    bool done = false;
    while (!done) {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
            if (message.message == WM_QUIT) {
                done = true;
            }
        }
        if (done) {
            break;
        }

        if (g_device_lost) {
            const HRESULT cooperative_level = g_device->TestCooperativeLevel();
            if (cooperative_level == D3DERR_DEVICELOST) {
                Sleep(10);
                continue;
            }
            if (cooperative_level == D3DERR_DEVICENOTRESET && !ResetDevice()) {
                Sleep(10);
                continue;
            }
            g_device_lost = false;
        }
        if (g_resize_width != 0 && g_resize_height != 0) {
            g_present_parameters.BackBufferWidth = g_resize_width;
            g_present_parameters.BackBufferHeight = g_resize_height;
            g_resize_width = 0;
            g_resize_height = 0;
            if (!ResetDevice()) {
                g_device_lost = true;
                continue;
            }
        }

        ImGui_ImplDX9_NewFrame();
        ImGui_ImplWin32_NewFrame();
        UpdateLauncherGamepad(gamepad, GetForegroundWindow() == hwnd);
        ImGui::NewFrame();
        DrawLauncherBackdrop();
        if (!frame_callback(images, context)) {
            done = true;
        }

        ImGui::EndFrame();
        g_device->SetRenderState(D3DRS_ZENABLE, FALSE);
        g_device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        g_device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        g_device->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(23, 23, 25), 1.0F, 0);
        if (SUCCEEDED(g_device->BeginScene())) {
            ImGui::Render();
            ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
            g_device->EndScene();
        }
        if (g_device->Present(nullptr, nullptr, nullptr, nullptr) == D3DERR_DEVICELOST) {
            g_device_lost = true;
        }
    }

    ImGui_ImplDX9_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    if (release_images) release_images();
    textures.clear();
    CleanupDevice();
    if (IsWindow(hwnd)) {
        DestroyWindow(hwnd);
        // WM_DESTROY posts WM_QUIT. Don't let it dismiss a subsequent launch error dialog.
        MSG quit{};
        PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE);
    }
    UnregisterClassW(window_class.lpszClassName, window_class.hInstance);
    if (error) {
        error->clear();
    }
    return true;
}

}  // namespace pal4::inject::launcher
