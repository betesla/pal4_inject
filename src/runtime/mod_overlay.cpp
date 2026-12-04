#include "mod_overlay.h"
#include "mod_session.h"

#include <algorithm>
#include <array>
#include <exception>
#include <utility>

#include <d3d9.h>

#include "imgui.h"
#include "imgui_impl_dx9.h"
#include "imgui_impl_win32.h"
#include "../mods/panel.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace pal4::inject {
namespace {

struct Overlay {
    std::vector<ModOverlayEntry> mods;
    ModOverlayApply apply;
    ImGuiContext* context = nullptr;
    IDirect3DDevice9* device = nullptr;
    HWND window = nullptr;
    int selected = 0;
    bool visible = false;
    bool f8_down = false;
    bool first_draw = true;
    nlohmann::json saved = nlohmann::json::object();
    nlohmann::json draft = nlohmann::json::object();
    pal4::mods::PanelState panel;
    std::string feedback;
};

// DllMain must not release D3D resources. The registered device shutdown
// callback owns that operation, and the OS reclaims process-lifetime memory.
Overlay& GetOverlay() {
    static auto* const overlay = new Overlay;
    return *overlay;
}

class ScopedContext {
public:
    explicit ScopedContext(ImGuiContext* next) : previous_(ImGui::GetCurrentContext()) {
        ImGui::SetCurrentContext(next);
    }
    ~ScopedContext() { ImGui::SetCurrentContext(previous_); }

private:
    ImGuiContext* previous_;
};

void LoadOverlayFont() {
    constexpr const char* candidates[] = {
        "msyh.ttc", "msyh.ttf", "simhei.ttf", "simsun.ttc",
    };
    std::array<char, MAX_PATH> windows_directory{};
    const auto length = GetWindowsDirectoryA(windows_directory.data(),
                                              static_cast<UINT>(windows_directory.size()));
    auto& io = ImGui::GetIO();
    for (const char* name : candidates) {
        if (!length || length >= windows_directory.size()) break;
        const auto path = std::string(windows_directory.data()) + "/Fonts/" + name;
        const DWORD attrs = GetFileAttributesA(path.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY) &&
            io.Fonts->AddFontFromFileTTF(path.c_str(), 18.0F, nullptr, io.Fonts->GetGlyphRangesChineseFull())) {
            return;
        }
    }
    io.Fonts->AddFontDefault();
}

bool InitializeOverlay(Overlay& overlay, IDirect3DDevice9* device, HWND window) {
    if (!window) {
        D3DDEVICE_CREATION_PARAMETERS params{};
        if (FAILED(device->GetCreationParameters(&params))) return false;
        window = params.hFocusWindow;
    }
    if (!IsWindow(window)) return false;
    // Respect contexts installed by another part of the host.
    auto* previous = ImGui::GetCurrentContext();
    auto* context = ImGui::CreateContext();
    ImGui::SetCurrentContext(context);
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.MouseDrawCursor = true;
    ImGui::StyleColorsDark();
    LoadOverlayFont();

    const bool win32_ok = ImGui_ImplWin32_Init(window);
    const bool dx9_ok = win32_ok && ImGui_ImplDX9_Init(device);
    if (!dx9_ok) {
        if (win32_ok) ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext(context);
        ImGui::SetCurrentContext(previous);
        return false;
    }
    ImGui::SetCurrentContext(previous);
    overlay.context = context;
    overlay.device = device;
    overlay.window = window;
    return true;
}

void ResetDraft(Overlay& overlay) {
    overlay.panel = {};
    overlay.feedback.clear();
    overlay.saved = overlay.mods.empty() ? nlohmann::json::object() :
        pal4::mods::ResolvePanelValues(overlay.mods[overlay.selected].panel,
                                       overlay.mods[overlay.selected].settings);
    overlay.draft = overlay.saved;
}

void CommitSettings(Overlay& overlay) {
    auto& mod = overlay.mods[overlay.selected];
    bool some_failed = false;
    bool restart_required = false;
    overlay.feedback.clear();
    for (auto& [key, value] : overlay.draft.items()) {
        const auto previous = overlay.saved.find(key);
        if (previous != overlay.saved.end() && *previous == value) continue;
        std::string error;
        try {
            if (pal4::mods::ValidatePanelValue(mod.panel, key, value, error) &&
                overlay.apply && overlay.apply(mod.id, key, value, error)) {
                overlay.saved[key] = value;
                mod.settings[key] = value;
                restart_required |= !pal4::mods::IsLivePanelField(mod.panel, key);
                continue;
            }
        } catch (const std::exception& exception) {
            error = exception.what();
        }
        some_failed = true;
        if (!overlay.feedback.empty()) overlay.feedback += "\n";
        overlay.feedback += key + " — " + (error.empty() ? "应用失败" : error);
        // Restore the accepted value instead of displaying a change rejected by the MOD.
        if (previous != overlay.saved.end()) value = *previous;
    }
    if (!some_failed) {
        overlay.feedback = restart_required ? "重启生效的设置已保存" : "实时设置已应用";
    }
}

void DrawOverlay(Overlay& overlay) {
    ImGui::SetNextWindowSize(ImVec2(620.0F, 480.0F), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(36.0F, 36.0F), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("PAL4Plus MOD 设置", &overlay.visible, ImGuiWindowFlags_NoSavedSettings)) {
        if (overlay.mods.empty()) {
            ImGui::TextDisabled("当前会话没有启用可配置的 MOD");
        } else {
            if (ImGui::BeginCombo("MOD", overlay.mods[overlay.selected].name.c_str())) {
                for (int i = 0; i < static_cast<int>(overlay.mods.size()); ++i) {
                    const bool is_selected = i == overlay.selected;
                    ImGui::PushID(overlay.mods[i].id.c_str());
                    if (ImGui::Selectable(overlay.mods[i].name.c_str(), is_selected) && !is_selected) {
                        overlay.selected = i;
                        ResetDraft(overlay);
                    }
                    if (is_selected) ImGui::SetItemDefaultFocus();
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            if (!overlay.feedback.empty()) ImGui::TextWrapped("%s", overlay.feedback.c_str());
            if (ImGui::BeginChild("fields", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() * 1.75F),
                                  ImGuiChildFlags_Borders)) {
                pal4::mods::DrawModPanel(overlay.mods[overlay.selected].panel, overlay.draft, overlay.panel);
            }
            ImGui::EndChild();
            ImGui::BeginDisabled(overlay.draft == overlay.saved);
            if (ImGui::Button("应用设置")) CommitSettings(overlay);
            ImGui::SameLine();
            if (ImGui::Button("恢复已保存值")) overlay.draft = overlay.saved;
            ImGui::EndDisabled();
        }
        ImGui::TextDisabled("F8 打开或关闭");
    }
    ImGui::End();
}

void RestoreGameCursor(const HWND window) {
    POINT cursor{};
    if (window && GetCursorPos(&cursor) && GetAncestor(WindowFromPoint(cursor), GA_ROOT) == window) {
        PostMessageW(window, WM_SETCURSOR, reinterpret_cast<WPARAM>(window),
                     MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
    }
}

bool IsInputMessage(const UINT message) {
    return (message >= WM_KEYFIRST && message <= WM_KEYLAST) ||
        (message >= WM_MOUSEFIRST && message <= WM_MOUSELAST) ||
        message == WM_INPUT || message == WM_IME_CHAR;
}

}  // namespace

void ConfigureModOverlay(std::vector<ModOverlayEntry> active, ModOverlayApply apply) {
    auto& overlay = GetOverlay();
    overlay.mods.clear();
    for (auto& mod : active) {
        std::string error;
        if (!mod.panel.empty() && pal4::mods::ValidatePanelSchema(mod.panel, error)) {
            overlay.mods.push_back(std::move(mod));
        }
    }
    overlay.selected = 0;
    overlay.apply = std::move(apply);
    ResetDraft(overlay);
}

void RefreshModOverlaySetting(std::string_view id, std::string_view field,
                              const nlohmann::json& value) {
    auto& overlay = GetOverlay();
    const auto mod = std::find_if(overlay.mods.begin(), overlay.mods.end(),
        [id](const auto& entry) { return entry.id == id; });
    if (mod != overlay.mods.end()) {
        mod->settings[std::string(field)] = value;
        if (&*mod == &overlay.mods[overlay.selected]) {
            ResetDraft(overlay);
        }
    }
}

void RenderModOverlay(IDirect3DDevice9* device, const HWND window) {
    auto& overlay = GetOverlay();
    if (!device || !overlay.visible) return;
    if (overlay.context && overlay.device != device) ShutdownModOverlay(overlay.device);
    if (!overlay.context && !InitializeOverlay(overlay, device, window)) return;
    ScopedContext context(overlay.context);
    ImGui_ImplDX9_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    DrawOverlay(overlay);
    if (!overlay.visible) RestoreGameCursor(overlay.window);
    ImGui::Render();
    ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
    if (overlay.first_draw) {
        overlay.first_draw = false;
        RecordModPhase("overlay_drawn");
    }
}

void InvalidateModOverlay(IDirect3DDevice9* device) {
    auto& overlay = GetOverlay();
    if (!overlay.context || overlay.device != device) return;
    ScopedContext context(overlay.context);
    ImGui_ImplDX9_InvalidateDeviceObjects();
}

void ShutdownModOverlay(IDirect3DDevice9* device) {
    auto& overlay = GetOverlay();
    if (!overlay.context || overlay.device != device) return;
    auto* previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(overlay.context);
    ImGui_ImplDX9_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext(overlay.context);
    ImGui::SetCurrentContext(previous == overlay.context ? nullptr : previous);
    overlay.context = nullptr;
    overlay.device = nullptr;
    overlay.window = nullptr;
}

bool HandleModOverlayMessage(const HWND window, const UINT message,
                             const WPARAM wparam, const LPARAM lparam) {
    auto& overlay = GetOverlay();
    if (window && overlay.window && window != overlay.window) return false;
    if (wparam == VK_F8 && (message == WM_KEYDOWN || message == WM_KEYUP)) {
        if (message == WM_KEYDOWN && !overlay.f8_down) {
            overlay.visible = !overlay.visible;
            RecordModPhase(overlay.visible ? "overlay_opened" : "overlay_closed");
            if (!overlay.visible) RestoreGameCursor(window);
        }
        overlay.f8_down = message == WM_KEYDOWN;
        return true;
    }
    if (message == WM_KILLFOCUS) overlay.f8_down = false;
    if (overlay.context && (overlay.visible || message == WM_KILLFOCUS)) {
        ScopedContext context(overlay.context);
        if (ImGui_ImplWin32_WndProcHandler(window, message, wparam, lparam)) return true;
    }
    return overlay.visible && IsInputMessage(message);
}

bool ModOverlayCapturesInput() {
    return GetOverlay().visible;
}

}  // namespace pal4::inject
