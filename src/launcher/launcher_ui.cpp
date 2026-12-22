#include "launcher_ui.h"
#include "hd_resolution.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <numeric>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_host.h"
#include "game_directory.h"
#include "game_detection.h"

#include <windows.h>
#include "launcher_mods_page.h"
#include "launcher_development_page.h"
#include "launcher_resources.h"
#include "update_arrow_button.h"
#include "../mods/game_profile.h"
#include "update_client.h"
#include "update_installer.h"
#include "pal4inject/dpi_override.h"
#include "pal4inject/runtime_paths.h"
#include "pal4inject/product_identity.h"
#include "pal4inject_build_info.h"

namespace pal4::inject::launcher {

namespace {

bool SaveLauncherDisplaySettingsImpl(const LauncherUiState& state, std::wstring* error) {
    if (!pal4::inject::SetGameDpiAwareness(state.game_exe, state.host_display.high_dpi, error)) return false;
    auto native = state.display;
    if (state.host_display.borderless) native.fullscreen = 0;
    return SaveGameConfig(state.config_path, native, error) &&
        SaveHostDisplaySettings(state.game_exe.parent_path(), state.host_display, error);
}

}  // namespace

bool SaveLauncherDisplaySettings(const LauncherUiState& state, std::wstring* error) {
    return SaveLauncherDisplaySettingsImpl(state, error);
}

namespace {

enum class LauncherPage {
    game = 0,
    mods,
    development,
    usage,
};

enum class LauncherNavigationRegion {
    sidebar = 0,
    content,
};

constexpr ImVec4 kChampagne{0.914F, 0.808F, 0.612F, 1.0F};
constexpr ImVec4 kFlowViolet{0.690F, 0.635F, 0.910F, 1.0F};
constexpr ImVec4 kFlowSilver{0.930F, 0.917F, 0.956F, 1.0F};

float AccentScale() {
    return std::clamp(ImGui::GetFontSize() / 18.0F, 0.75F, 1.75F);
}

// Fixed layout sizes are authored at 96 DPI; scale them with the host so they
// stay proportional to the DPI-scaled fonts on scaled Windows desktops.
float Px(const float value) {
    return value * ImGuiHostDpiScale();
}

void DrawFlowingBorder(ImVec2 min, ImVec2 max, bool primary, bool emphasized) {
    const float scale = AccentScale();
    const float inset = 2.0F * scale;
    min.x += inset;
    min.y += inset;
    max.x -= inset;
    max.y -= inset;
    const float width = max.x - min.x;
    const float height = max.y - min.y;
    if (width <= 0.0F || height <= 0.0F) return;

    const float radius = (std::min)({8.0F * scale, width * 0.5F, height * 0.5F});
    auto* const draw = ImGui::GetWindowDrawList();
    const auto edge = primary ? kChampagne : kFlowViolet;
    draw->AddRect(min, max, ImGui::GetColorU32(
        ImVec4(edge.x, edge.y, edge.z, primary ? 0.48F : 0.34F)), radius, 0, scale);

    // Sample the rounded perimeter by distance so the trace moves evenly
    // through corners and along the much longer horizontal edges.
    constexpr std::size_t kPointsPerCorner = 5;
    constexpr std::size_t kPointCount = 4 * kPointsPerCorner;
    std::array<ImVec2, kPointCount> points{};
    const std::array<ImVec2, 4> centers{{
        {max.x - radius, min.y + radius}, {max.x - radius, max.y - radius},
        {min.x + radius, max.y - radius}, {min.x + radius, min.y + radius},
    }};
    constexpr float kQuarterTurn = 1.5707963F;
    for (std::size_t corner = 0; corner < centers.size(); ++corner) {
        for (std::size_t step = 0; step < kPointsPerCorner; ++step) {
            const float angle = kQuarterTurn * (static_cast<float>(corner) - 1.0F +
                static_cast<float>(step) / static_cast<float>(kPointsPerCorner - 1));
            points[corner * kPointsPerCorner + step] = {
                centers[corner].x + radius * std::cos(angle),
                centers[corner].y + radius * std::sin(angle),
            };
        }
    }
    std::array<float, kPointCount + 1> distances{};
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto& next = points[(i + 1) % points.size()];
        distances[i + 1] = distances[i] + std::hypot(next.x - points[i].x, next.y - points[i].y);
    }
    const float perimeter = distances.back();
    const auto point_at = [&](float distance) {
        distance = std::fmod(distance, perimeter);
        const auto segment = static_cast<std::size_t>(
            std::upper_bound(distances.begin(), distances.end(), distance) - distances.begin() - 1);
        const float t = (distance - distances[segment]) / (distances[segment + 1] - distances[segment]);
        return ImLerp(points[segment], points[(segment + 1) % points.size()], t);
    };

    constexpr int kTraceSegments = 32;
    const double period = primary ? 3.2 : 4.8;
    const float start = perimeter * static_cast<float>(std::fmod(ImGui::GetTime(), period) / period);
    const float length = perimeter * (primary ? 0.27F : 0.21F);
    const float strength = emphasized ? (primary ? 0.94F : 0.72F) : (primary ? 0.62F : 0.54F);
    const float glow_width = (emphasized ? 4.5F : 3.0F) * scale;
    auto previous = point_at(start);
    for (int i = 1; i <= kTraceSegments; ++i) {
        const float t = static_cast<float>(i) / kTraceSegments;
        const auto next = point_at(start + t * length);
        const float falloff = std::sin((t - 0.5F / kTraceSegments) * 2.0F * kQuarterTurn);
        const auto highlight = ImLerp(kFlowViolet, kFlowSilver, falloff * falloff);
        draw->AddLine(previous, next, ImGui::GetColorU32(
            ImVec4(kFlowViolet.x, kFlowViolet.y, kFlowViolet.z, falloff * strength * 0.20F)), glow_width);
        draw->AddLine(previous, next, ImGui::GetColorU32(
            ImVec4(highlight.x, highlight.y, highlight.z, falloff * strength)), (primary ? 1.45F : 1.15F) * scale);
        previous = next;
    }
}

struct CpkCheckProgress {
    std::atomic<std::size_t> completed{0};
    std::atomic<std::size_t> total{0};
    std::atomic<bool> stop{false};
};

struct GameCheck {
    GamePlatform platform = GamePlatform::manual;
    std::vector<CpkResult> rows;
};

struct LauncherViewState {
    LauncherUiState* launcher = nullptr;
    update::Client* updater = nullptr;
    std::future<void> cancel_update;
    std::future<std::size_t> directory_task;
    std::string directory_feedback;
    bool directory_checked = false;
    bool directory_has_backup = false;
    bool directory_restoring = false;
    std::future<GameCheck> cpk_task;
    std::shared_ptr<CpkCheckProgress> cpk_progress;
    GameCheck check;
    std::string cpk_feedback;
    LauncherPage page = LauncherPage::game;
    LauncherNavigationRegion navigation_region =
        LauncherNavigationRegion::sidebar;
    bool open_mod_catalog = false;
    bool focus_sidebar = false;
    bool focus_content = false;
    bool keep_open = true;

    ~LauncherViewState() {
        if (cpk_progress) cpk_progress->stop.store(true);
    }
};

LauncherPage StepLauncherPage(
    const LauncherPage page,
    const int delta) noexcept {
    constexpr int kPageCount =
        static_cast<int>(LauncherPage::usage) + 1;
    int next = (static_cast<int>(page) + delta) % kPageCount;
    if (next < 0) {
        next += kPageCount;
    }
    return static_cast<LauncherPage>(next);
}

void FocusCurrentWindowFirstItem() {
    auto* const window = ImGui::GetCurrentWindow();
    ImGui::FocusWindow(window);
    ImGui::NavInitWindow(window, true);
    ImGui::SetNavCursorVisibleAfterMove();
}

void FocusLastSubmittedItem() {
    auto& context = *GImGui;
    if (context.LastItemData.ID == 0) {
        return;
    }
    auto* const window = ImGui::GetCurrentWindow();
    ImGui::SetNavWindow(window);
    ImGui::SetNavID(
        context.LastItemData.ID,
        window->DC.NavLayerCurrent,
        context.CurrentFocusScopeId,
        ImGui::WindowRectAbsToRel(window, context.LastItemData.NavRect));
    ImGui::SetNavCursorVisibleAfterMove();
}

void EnterLauncherContent(LauncherViewState* const view) {
    if (!view) {
        return;
    }
    view->navigation_region = LauncherNavigationRegion::content;
    view->focus_content = true;
    view->focus_sidebar = false;
}

void SelectLauncherSidebarPage(
    LauncherViewState* const view,
    const int delta) {
    if (!view) {
        return;
    }
    view->page = StepLauncherPage(view->page, delta);
    view->navigation_region = LauncherNavigationRegion::sidebar;
    view->focus_sidebar = true;
    view->focus_content = false;
}

void UpdateLauncherGlobalGamepadActions(LauncherViewState* const view) {
    if (!view || !view->launcher) {
        return;
    }
    const bool popup_open = ImGui::IsPopupOpen(
        nullptr,
        ImGuiPopupFlags_AnyPopupId |
            ImGuiPopupFlags_AnyPopupLevel);
    if (popup_open) {
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadStart, false)) {
        view->launcher->accepted = true;
        view->keep_open = false;
    } else if (ImGui::IsKeyPressed(ImGuiKey_GamepadBack, false)) {
        view->keep_open = false;
    }
}

void UpdateLauncherGamepadHierarchy(LauncherViewState* const view) {
    if (!view) {
        return;
    }
    if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
        return; // Let the update dialog and other modals own controller navigation.
    }
    if (view->navigation_region == LauncherNavigationRegion::content) {
        const bool popup_open = ImGui::IsPopupOpen(
            nullptr,
            ImGuiPopupFlags_AnyPopupId |
                ImGuiPopupFlags_AnyPopupLevel);
        if (!popup_open &&
            ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
            view->navigation_region = LauncherNavigationRegion::sidebar;
            view->focus_sidebar = true;
            view->focus_content = false;
        }
        return;
    }

    if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp, false)) {
        SelectLauncherSidebarPage(view, -1);
    } else if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown, false)) {
        SelectLauncherSidebarPage(view, 1);
    } else if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false)) {
        EnterLauncherContent(view);
    } else if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, false) ||
               ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, false)) {
        view->focus_sidebar = true;
        view->focus_content = false;
    }
}

std::string Utf8FromWide(const std::wstring_view text) {
    if (text.empty()) {
        return {};
    }
    const int required = WideCharToMultiByte(
        CP_UTF8,
        0,
        text.data(),
        static_cast<int>(text.size()),
        nullptr,
        0,
        nullptr,
        nullptr);
    if (required <= 0) {
        return {};
    }
    std::string result(static_cast<std::size_t>(required), '\0');
    WideCharToMultiByte(
        CP_UTF8,
        0,
        text.data(),
        static_cast<int>(text.size()),
        result.data(),
        required,
        nullptr,
        nullptr);
    return result;
}

std::string PathText(const std::filesystem::path& path) {
    return Utf8FromWide(path.wstring());
}

struct AspectTag {
    std::string label;
    ImVec4 color;
};

AspectTag AspectTagFor(const int width, const int height) {
    const ImVec4 neutral{0.72F, 0.73F, 0.78F, 1.0F};
    if (width <= 0 || height <= 0) {
        return {"其他", neutral};
    }
    const double ratio = static_cast<double>(width) / static_cast<double>(height);
    struct NamedRatio {
        double ratio;
        double tolerance;
        const char* label;
        ImVec4 color;
    };
    // Display names follow how Windows and players refer to common panels;
    // 21:9 covers both 64:27 (2560x1080) and 3440x1440.
    static const NamedRatio kNamed[] = {
        {4.0 / 3.0, 0.012, "4:3", {0.93F, 0.81F, 0.55F, 1.0F}},
        {16.0 / 10.0, 0.012, "16:10", {0.45F, 0.85F, 0.75F, 1.0F}},
        {16.0 / 9.0, 0.012, "16:9", {0.56F, 0.74F, 1.00F, 1.0F}},
        {5.0 / 4.0, 0.010, "5:4", {0.98F, 0.67F, 0.42F, 1.0F}},
        {3.0 / 2.0, 0.012, "3:2", {0.63F, 0.86F, 0.52F, 1.0F}},
        {64.0 / 27.0, 0.040, "21:9", {0.80F, 0.62F, 0.98F, 1.0F}},
        {32.0 / 9.0, 0.060, "32:9", {0.95F, 0.53F, 0.59F, 1.0F}},
    };
    for (const auto& named : kNamed) {
        if (std::fabs(ratio - named.ratio) <= named.tolerance) {
            return {named.label, named.color};
        }
    }
    const int divisor = std::gcd(width, height);
    const int reduced_width = width / divisor;
    const int reduced_height = height / divisor;
    if (reduced_width <= 64 && reduced_height <= 64) {
        return {std::to_string(reduced_width) + ":" + std::to_string(reduced_height), neutral};
    }
    return {"其他", neutral};
}

ImVec2 AspectBadgeSize(const AspectTag& tag) {
    const ImVec2 text = ImGui::CalcTextSize(tag.label.c_str());
    return {text.x + Px(10.0F), text.y + Px(3.0F)};
}

void DrawAspectBadge(ImDrawList* const draw, const ImVec2 min, const AspectTag& tag) {
    const ImVec2 size = AspectBadgeSize(tag);
    const ImVec2 max{min.x + size.x, min.y + size.y};
    const float rounding = Px(3.5F);
    draw->AddRectFilled(min, max,
        ImGui::GetColorU32(ImVec4(tag.color.x, tag.color.y, tag.color.z, 0.18F)), rounding);
    draw->AddRect(min, max,
        ImGui::GetColorU32(ImVec4(tag.color.x, tag.color.y, tag.color.z, 0.62F)), rounding, 0, 1.0F);
    const ImVec2 text = ImGui::CalcTextSize(tag.label.c_str());
    draw->AddText(ImVec2(min.x + Px(5.0F), min.y + (size.y - text.y) * 0.5F),
        ImGui::GetColorU32(tag.color), tag.label.c_str());
}

void DrawResolutionCombo(
    LauncherUiState& state,
    std::span<const Resolution> available) {
    auto& config = state.display;
    float label_width = ImGui::CalcTextSize("自定义…").x;
    float badge_width = AspectBadgeSize(AspectTagFor(config.width, config.height)).x;
    for (const auto& resolution : available) {
        const std::string label =
            std::to_string(resolution.width) + " × " + std::to_string(resolution.height);
        label_width = (std::max)(label_width, ImGui::CalcTextSize(label.c_str()).x);
        badge_width = (std::max)(badge_width,
            AspectBadgeSize(AspectTagFor(resolution.width, resolution.height)).x);
    }
    const float row_width = label_width + badge_width + Px(16.0F);
    const std::string preview =
        std::to_string(config.width) + " × " + std::to_string(config.height);
    ImGui::TextUnformatted("分辨率");
    ImGui::SameLine(Px(135.0F));
    ImGui::SetNextItemWidth(row_width + Px(24.0F));
    const bool open = ImGui::BeginCombo("##resolution", preview.c_str());
    const ImVec2 header_min = ImGui::GetItemRectMin();
    const ImVec2 header_max = ImGui::GetItemRectMax();
    if (open) {
        for (const auto& resolution : available) {
            const std::string item =
                std::to_string(resolution.width) + " × " + std::to_string(resolution.height);
            const AspectTag tag = AspectTagFor(resolution.width, resolution.height);
            const bool selected = !state.show_custom_resolution &&
                resolution.width == config.width && resolution.height == config.height;
            if (ImGui::Selectable(item.c_str(), selected,
                    ImGuiSelectableFlags_None, ImVec2(row_width, 0.0F))) {
                config.width = resolution.width;
                config.height = resolution.height;
                state.show_custom_resolution = false;
                state.display_feedback.clear();
            }
            const ImVec2 item_min = ImGui::GetItemRectMin();
            const ImVec2 item_max = ImGui::GetItemRectMax();
            const ImVec2 badge = AspectBadgeSize(tag);
            DrawAspectBadge(ImGui::GetWindowDrawList(),
                ImVec2(item_max.x - Px(5.0F) - badge.x,
                    (item_min.y + item_max.y - badge.y) * 0.5F),
                tag);
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        if (ImGui::Selectable("自定义…", state.show_custom_resolution,
                ImGuiSelectableFlags_None, ImVec2(row_width, 0.0F))) {
            state.show_custom_resolution = true;
        }
        ImGui::EndCombo();
    }
    const AspectTag current = AspectTagFor(config.width, config.height);
    const ImVec2 badge = AspectBadgeSize(current);
    DrawAspectBadge(ImGui::GetWindowDrawList(),
        ImVec2(header_max.x - Px(22.0F) - badge.x,
            (header_min.y + header_max.y - badge.y) * 0.5F),
        current);
}

void DrawDisplayModeSetting(LauncherUiState* state) {
    ImGui::TextUnformatted("显示模式");
    ImGui::SameLine(Px(135.0F));
    constexpr const char* modes[]{"普通窗口", "无边框窗口", "独占全屏"};
    int mode = state->host_display.borderless ? 1 : (state->display.fullscreen ? 2 : 0);
    if (ImGui::Combo("##display_mode", &mode, modes, IM_ARRAYSIZE(modes))) {
        state->host_display.borderless = mode == 1;
        state->display.fullscreen = mode == 2 ? 1 : 0;
        state->display_feedback.clear();
    }
}

std::string MonitorLabel(const MonitorDisplayInfo& info, std::size_t number) {
    auto label = std::to_string(number) + " · " + info.display_name;
    if (info.desktop_width > 0 && info.desktop_height > 0) {
        label += " · 桌面 " + std::to_string(info.desktop_width) + " × " +
            std::to_string(info.desktop_height);
    }
    if (info.scale_percent > 0 && info.scale_percent != 100) {
        label += " · 缩放 " + std::to_string(info.scale_percent) + "%";
    }
    return label +
        (info.primary ? " · 主显示器" : "");
}

std::span<const Resolution> DrawDisplayMonitorSetting(LauncherUiState* state) {
    const auto primary = state->monitors.empty()
        ? std::span<const Resolution>{} : std::span<const Resolution>{state->monitors.front().resolutions};
    if (!state->host_display.borderless) return primary;
    auto& requested = state->host_display.monitor;
    const auto selected = std::find_if(state->monitors.begin(), state->monitors.end(),
        [&](const auto& monitor) { return monitor.device_name == requested; });
    const auto automatic = "自动选择主显示器";
    const auto preview = requested.empty() ? std::string(automatic) :
        selected == state->monitors.end() ? "所选显示器未连接，将使用主显示器" :
        MonitorLabel(*selected, static_cast<std::size_t>(selected - state->monitors.begin()) + 1);

    ImGui::TextUnformatted("显示器");
    ImGui::SameLine(Px(135.0F));
    if (ImGui::BeginCombo("##display_monitor", preview.c_str())) {
        if (ImGui::Selectable(automatic, requested.empty())) {
            requested.clear();
            state->display_feedback.clear();
        }
        for (std::size_t index = 0; index < state->monitors.size(); ++index) {
            const auto& monitor = state->monitors[index];
            const bool is_selected = requested == monitor.device_name;
            if (ImGui::Selectable(MonitorLabel(monitor, index + 1).c_str(), is_selected)) {
                requested = monitor.device_name;
                state->display_feedback.clear();
            }
            if (is_selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    const auto current = std::find_if(state->monitors.begin(), state->monitors.end(),
        [&](const auto& monitor) { return monitor.device_name == requested; });
    return current == state->monitors.end() ? primary : std::span<const Resolution>{current->resolutions};
}

void DrawCustomResolution(LauncherUiState* const state) {
    ImGui::TextUnformatted("自定义分辨率");
    ImGui::SameLine(Px(135.0F));
    ImGui::SetNextItemWidth(Px(140.0F));
    ImGui::InputInt("##custom_width", &state->display.width, 0, 0);
    ImGui::SameLine();
    ImGui::TextUnformatted("×");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(Px(140.0F));
    ImGui::InputInt("##custom_height", &state->display.height, 0, 0);
    state->display.width = std::clamp(state->display.width, 320, 20000);
    state->display.height = std::clamp(state->display.height, 240, 20000);
    ImGui::SameLine();
    const AspectTag tag = AspectTagFor(state->display.width, state->display.height);
    const ImVec2 badge = AspectBadgeSize(tag);
    const ImVec2 cursor = ImGui::GetCursorScreenPos();
    const float row = ImGui::GetFrameHeight();
    DrawAspectBadge(ImGui::GetWindowDrawList(),
        ImVec2(cursor.x, cursor.y + (row - badge.y) * 0.5F), tag);
    ImGui::Dummy(ImVec2(badge.x, row));
}

// Align wrapped help with the checkbox label, including at high display scales.
bool DrawLaunchOption(const char* group, const char* label, bool& value, const char* help,
                      const char* disabled_reason = nullptr) {
    ImGui::Dummy(ImVec2(0, Px(4.0F)));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(group);
    ImGui::SameLine(Px(135.0F));
    const float text_x = ImGui::GetCursorPosX() + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x;
    ImGui::BeginDisabled(disabled_reason != nullptr);
    const bool changed = ImGui::Checkbox(label, &value);
    ImGui::EndDisabled();

    const float indent = text_x - ImGui::GetCursorPosX();
    ImGui::Indent(indent);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.72F, 0.71F, 0.75F, 1.0F));
    ImGui::PushTextWrapPos(0.0F);
    ImGui::TextUnformatted(help);
    if (disabled_reason) {
        ImGui::TextColored(kChampagne, "%s", disabled_reason);
    }
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::Unindent(indent);
    return changed;
}

void DrawLaunchOptions(LauncherUiState& state) {
    auto& settings = state.host_display;
    bool vsync = state.display.sync != 0;
    bool changed = DrawLaunchOption("画面选项", "垂直同步", vsync,
        "转动视角时，如果画面像被横着切开一样，开启此项可以减少撕裂。建议开启。");
    if (changed) state.display.sync = vsync ? 1 : 0;
    changed |= DrawLaunchOption("窗口缩放", "高 DPI 适配（实验性）", settings.high_dpi,
        "可避免游戏窗口被放大后超出屏幕。如果 Windows「显示设置 → 缩放与布局」中的缩放比例超过 100%，建议启用此项。");
    changed |= DrawLaunchOption("内存选项", "启用 4GB 内存支持（实验性）", settings.large_address_aware,
        "遇到内存问题，建议优先启用「内存优化补丁」MOD。若仍因内存不足而闪退，再尝试开启此项。\n"
        "4GB 内存支持仅适用于 64 位 Windows，可能导致高位地址错误，不建议长期启用。",
        settings.launch_via_steam ? "如需启用，请先取消勾选下方的「记录 Steam 游戏时长」。" : nullptr);
    if (state.steam_install) {
        changed |= DrawLaunchOption("启动方式", "记录 Steam 游戏时长", settings.launch_via_steam,
            "请先登录 Steam。游戏会直接启动并加载 MOD，退出游戏后自动停止计时。",
            settings.large_address_aware ? "如需启用，请先取消勾选上方的「启用 4GB 内存支持」。" : nullptr);
    }
    if (changed) state.display_feedback.clear();
}

void DrawDisplaySettings(LauncherUiState* const state) {
    ImGui::BeginChild(
        "display_settings", ImVec2(0.0F, 0.0F),
        ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened | ImGuiChildFlags_AutoResizeY);
    ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x - Px(135.0F));
    DrawDisplayModeSetting(state);
    const auto available = DrawDisplayMonitorSetting(state);
    DrawResolutionCombo(*state, available);
    if (state->show_custom_resolution) DrawCustomResolution(state);
    ImGui::PopItemWidth();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, Px(2.0F)));
    ImGui::Separator();
    DrawLaunchOptions(*state);
    ImGui::PopStyleVar();
    ImGui::Dummy(ImVec2(0, Px(1.0F)));
    ImGui::SetCursorPosX(Px(135.0F));
    if (ImGui::Button("保存启动设置")) {
        std::wstring error;
        if (!pal4::mods::IdentifyGame(state->game_exe)) {
            error = L"游戏程序校验失败，请用安装器修复。";
        } else if (SaveLauncherDisplaySettings(*state, &error)) {
            state->display_feedback = "启动设置已保存，下次启动生效。";
        }
        if (!error.empty()) state->display_feedback = Utf8FromWide(error);
    }
    if (!state->display_feedback.empty()) ImGui::TextWrapped("%s", state->display_feedback.c_str());
    ImGui::EndChild();
}

void UpdateDirectoryTask(LauncherViewState* view) {
    if (!view->directory_task.valid() ||
        view->directory_task.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    std::string feedback;
    try {
        const auto count = view->directory_task.get();
        feedback = view->directory_restoring
            ? "已恢复 " + std::to_string(count) + " 项。"
            : count ? "已收纳 " + std::to_string(count) + " 项到 mods/rootelse。"
                    : "游戏目录中没有需要收纳的项目。";
    } catch (const std::exception& problem) {
        feedback = problem.what();
    }
    view->directory_feedback = std::move(feedback);
    view->directory_checked = false;
}

void DrawDirectoryButton(LauncherViewState* view) {
    const auto& game = view->launcher->game_exe;
    if (!view->directory_task.valid() && !view->directory_checked) {
        view->directory_checked = true;
        view->directory_has_backup = false;
        try {
            view->directory_has_backup = HasGameDirectoryBackup(game);
        } catch (const std::exception& problem) {
            view->directory_feedback = problem.what();
        }
    }
    ImGui::BeginDisabled(view->directory_task.valid() || game.empty());
    if (ImGui::Button(view->directory_has_backup ? "恢复目录" : "清理目录")) {
        view->directory_restoring = view->directory_has_backup;
        view->directory_feedback = view->directory_restoring ? "正在恢复目录…" : "正在清理目录…";
        try {
            view->directory_task = std::async(std::launch::async,
                [game, restore = view->directory_restoring] {
                    return restore ? RestoreGameDirectory(game) : TidyGameDirectory(game);
                });
        } catch (const std::exception& problem) {
            view->directory_feedback = problem.what();
        }
    }
    ImGui::EndDisabled();
}

void StartGameCheck(LauncherViewState& view) {
    const auto directory = view.launcher->game_exe.parent_path();
    view.cpk_feedback.clear();
    view.check = {};
    view.cpk_progress = std::make_shared<CpkCheckProgress>();
    try {
        // Capture only owned data; closing the manager need not wait for a large CPK.
        std::packaged_task<GameCheck()> task([directory, progress = view.cpk_progress] {
            const auto platform = InstalledPlatform(directory);
            auto rows = CheckGameCpks(directory, [progress](std::size_t done, std::size_t total, const CpkResult&) {
                if (progress->stop.load()) throw std::runtime_error("已停止校验。");
                progress->total.store(total);
                progress->completed.store(done);
            });
            return GameCheck{platform, std::move(rows)};
        });
        auto result = task.get_future();
        std::thread(std::move(task)).detach();
        view.cpk_task = std::move(result);
    } catch (const std::exception& problem) {
        view.cpk_feedback = problem.what();
    }
}

void DrawCpkDetails(const std::vector<CpkResult>& rows) {
    if (!ImGui::BeginTable("cpk_results", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) return;
    ImGui::TableSetupColumn("文件");
    ImGui::TableSetupColumn("状态", ImGuiTableColumnFlags_WidthFixed, Px(130));
    ImGui::TableHeadersRow();
    for (const auto& item : rows) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextUnformatted(item.name.c_str());
        if ((!item.expected_sha256.empty() || !item.actual_sha256.empty()) && ImGui::BeginItemTooltip()) {
            if (!item.expected_sha256.empty()) ImGui::Text("原版 SHA-256：%s", item.expected_sha256.c_str());
            if (!item.actual_sha256.empty()) ImGui::Text("当前 SHA-256：%s", item.actual_sha256.c_str());
            ImGui::EndTooltip();
        }
        ImGui::TableSetColumnIndex(1);
        const auto color = item.status == CpkStatus::original ? ImVec4(0.55F, 0.83F, 0.71F, 1.0F)
            : item.status == CpkStatus::extra ? ImVec4(0.96F, 0.78F, 0.49F, 1.0F)
                                              : ImVec4(1.0F, 0.56F, 0.54F, 1.0F);
        ImGui::TextColored(color, "%s", CpkStatusName(item.status).c_str());
    }
    ImGui::EndTable();
}

void DrawGameCheck(LauncherViewState& view) {
    if (!view.cpk_progress) StartGameCheck(view);
    if (view.cpk_task.valid() && view.cpk_task.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            view.check = view.cpk_task.get();
        } catch (const std::exception& problem) {
            view.cpk_feedback = problem.what();
        }
    }

    if (view.cpk_task.valid()) {
        const auto total = view.cpk_progress->total.load();
        const auto done = view.cpk_progress->completed.load();
        ImGui::TextDisabled("正在校验游戏资源…");
        const auto label = total ? std::to_string(done) + " / " + std::to_string(total) : "正在读取…";
        ImGui::ProgressBar(total ? static_cast<float>(done) / static_cast<float>(total) : 0.0F,
                           ImVec2(-1.0F, 0), label.c_str());
        return;
    }

    const auto& rows = view.check.rows;
    const auto edition = GameEdition(view.check.platform, rows);
    const auto warnings = CpkWarnings(rows);
    const auto passed = std::ranges::count(rows, CpkStatus::original, &CpkResult::status);
    const auto standard = std::ranges::count_if(rows, [](const auto& row) { return !row.expected_sha256.empty(); });
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(kChampagne, "游戏版本：%s", edition.c_str());
    if (standard) {
        ImGui::SameLine();
        ImGui::TextDisabled("CPK 校验：%td / %td 通过", passed, standard);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(view.directory_task.valid());
    const bool repeat = ImGui::SmallButton("重新校验");
    ImGui::EndDisabled();

    if (!view.cpk_feedback.empty() || !warnings.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.62F, 0.48F, 1.0F));
        if (!view.cpk_feedback.empty()) ImGui::TextWrapped("无法完成校验：%s", view.cpk_feedback.c_str());
        if (!warnings.empty()) {
            ImGui::TextWrapped("CPK 校验未通过：%s", warnings.c_str());
            ImGui::TextWrapped("游戏可能崩溃。%s", CpkRepairAdvice(view.check.platform).c_str());
        }
        ImGui::PopStyleColor();
    }
    for (const auto& item : rows) {
        if (item.status == CpkStatus::extra) ImGui::TextWrapped("额外 CPK：%s", item.name.c_str());
    }
    if (!rows.empty() && ImGui::TreeNode("全部 CPK 校验记录")) {
        DrawCpkDetails(rows);
        ImGui::TreePop();
    }
    if (repeat) StartGameCheck(view);
}

void DrawGamePage(LauncherViewState* const view) {
    auto* const state = view->launcher;
    if (state->game_exe.empty()) {
        ImGui::TextWrapped("未找到游戏文件。请使用安装器将 PAL4Mods 安装到游戏根目录。");
        return;
    }
    DrawGameCheck(*view);
    ImGui::SeparatorText("启动设置");
    ImGui::BeginDisabled(view->directory_task.valid());
    DrawDisplaySettings(state);
    ImGui::EndDisabled();
    DrawDirectoryButton(view);
    if (!view->directory_feedback.empty()) ImGui::TextWrapped("%s", view->directory_feedback.c_str());
}

void DrawUsagePage() {
    const auto item = [](const char* text) {
        ImGui::Bullet();
        ImGui::TextWrapped("%s", text);
    };

    ImGui::SeparatorText("首次使用");
    item("请在安装器中选择游戏目录。安装后，「游戏」页顶部会显示版本和 CPK 校验结果。");
    item("宿主不预装 MOD。打开「官方目录」联网下载并安装所需的 MOD，再到「已安装」按需启用。");
    item("第三方 MOD 可通过「其他来源」联网安装，也可导入已经下载的本地 ZIP。");
    item("安装器先备份原文件，确认 DLL 冲突后才替换。要还原，请退出管理器并运行 Uninstall-PAL4Mods.exe。");
    item("安装后可点底部的「启动游戏」，也可直接运行原版游戏程序。");

    ImGui::Spacing();
    ImGui::SeparatorText("MOD 设置");
    item("在「已安装」点击相应 MOD 的「设置」。在管理器中保存的设置下次启动生效。");
    item("游戏内按 F8 打开或关闭 MOD 设置。点击「应用设置」后，实时选项立即生效，其余选项需要重启游戏。");

    ImGui::Spacing();
    ImGui::SeparatorText("优先级与资源覆盖");
    item("用「优先级」列的上下箭头调整顺序。多个 MOD 覆盖同一资源时，列表靠上的 MOD 优先。");
    item("在「资源覆盖」可查询资源由哪项 MOD 提供。启停和排序在下次启动生效。");

    ImGui::Spacing();
    ImGui::SeparatorText("显示与 MOD 总开关");
    item("在「游戏 → 启动设置」选择普通窗口、无边框窗口或独占全屏。保存后重启游戏生效。");
    item("关闭「MOD 管理」顶部的「启用 MOD」，各项勾选会变灰并保留原状。下次启动不加载 MOD。重新打开总开关并重启即可恢复。");

    ImGui::Spacing();
    ImGui::SeparatorText("游戏目录");
    item("退出游戏后，可在「游戏」页清理目录。其他文件收纳到 mods/rootelse，点「恢复目录」可移回原位。");
}

void DrawSidebarPageItem(
    LauncherViewState* const view,
    const char* const label,
    const LauncherPage page) {
    const float kRowHeight = Px(38.0F);
    const bool selected = view->page == page;
    const auto min = ImGui::GetCursorScreenPos();
    const ImVec2 max(min.x + ImGui::GetContentRegionAvail().x, min.y + kRowHeight);
    if (selected) {
        const float inset = AccentScale();
        if (ImGui::IsRectVisible(min, max)) {
            ImGui::GetWindowDrawList()->AddRectFilled(
                ImVec2(min.x, min.y + inset), ImVec2(max.x, max.y - inset),
                ImGui::GetColorU32(ImVec4(0.205F, 0.198F, 0.211F, 1.0F)), 9.0F * inset);
        }
        const ImVec4 transparent(0.0F, 0.0F, 0.0F, 0.0F);
        ImGui::PushStyleColor(ImGuiCol_Text, kChampagne);
        ImGui::PushStyleColor(ImGuiCol_Header, transparent);
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, transparent);
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, transparent);
    }
    ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.075F, 0.5F));
    const bool pressed = ImGui::Selectable(label, selected, 0, ImVec2(0.0F, kRowHeight));
    ImGui::PopStyleVar();
    if (selected) {
        ImGui::PopStyleColor(4);
        if (ImGui::IsItemVisible()) {
            DrawFlowingBorder(min, max, false, ImGui::IsItemHovered() || ImGui::IsItemFocused());
        }
    }
    if (pressed) {
        view->page = page;
        EnterLauncherContent(view);
    }
    if (view->focus_sidebar && view->page == page) {
        FocusLastSubmittedItem();
        view->focus_sidebar = false;
    }
}

bool IsUpdateBusy(const update::Phase phase) {
    return phase == update::Phase::downloading || phase == update::Phase::verifying ||
        phase == update::Phase::waiting_for_game || phase == update::Phase::ready;
}

void DrawUpdateDialog(LauncherViewState* const view) {
    const auto status = view->updater->Snapshot();
    ImGui::SetNextWindowSize(ImVec2(Px(580.0F), Px(430.0F)), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("更新 PAL4Plus", nullptr, ImGuiWindowFlags_NoResize)) return;
    ImGui::Text("当前版本 %s  →  新版本 %s", kPal4InjectVersion, status.version.c_str());
    ImGui::Separator();
    ImGui::BeginChild("update_notes", ImVec2(0.0F, Px(210.0F)), ImGuiChildFlags_Borders);
    ImGui::TextWrapped("%s", status.notes.empty() ? "此版本未提供更新说明。" : status.notes.c_str());
    ImGui::EndChild();
    if (!status.message.empty()) ImGui::TextWrapped("%s", status.message.c_str());
    if (status.phase == update::Phase::downloading) ImGui::ProgressBar(status.progress);
    if (view->cancel_update.valid()) {
        ImGui::TextDisabled("正在取消更新…");
    } else if (status.phase == update::Phase::available || status.phase == update::Phase::failed) {
        ImGui::TextWrapped("更新前保存当前设置，完成后重新打开启动器。游戏存档将保留。");
        if (ImGui::Button(status.phase == update::Phase::failed ? "重试更新" : "更新并重启", ImVec2(Px(150.0F), Px(32.0F))))
            view->updater->Download();
        ImGui::SameLine();
        if (ImGui::Button("稍后", ImVec2(Px(90.0F), Px(32.0F)))) ImGui::CloseCurrentPopup();
    } else if (status.phase == update::Phase::ready) {
        view->launcher->update_stage = view->updater->TakeReadyStage();
        view->keep_open = false;
    } else if (IsUpdateBusy(status.phase)) {
        if (ImGui::Button("取消更新", ImVec2(Px(150.0F), Px(32.0F)))) {
            view->cancel_update = std::async(std::launch::async, [updater = view->updater] {
                updater->Cancel();
            });
        }
    }
    ImGui::EndPopup();
}

void DrawSidebar(LauncherViewState* const view) {
    ImGui::PushFont(nullptr, 22.0F);
    ImGui::TextColored(kChampagne, "PAL4Mods");
    ImGui::PopFont();
    ImGui::TextDisabled("%s", kPal4InjectVersion);
    const auto update_status = view->updater->Snapshot();
    if (!update_status.version.empty() && update_status.phase != update::Phase::checking &&
        update_status.phase != update::Phase::idle) {
        ImGui::SameLine();
        const float size = ImGui::GetFontSize() + Px(6.0F);
        if (DrawUpdateArrowButton("##update_available", size)) {
            ImGui::OpenPopup("更新 PAL4Plus");
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("发现新版 %s，点击更新", update_status.version.c_str());
    }
    DrawUpdateDialog(view);
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    DrawSidebarPageItem(view, "游戏", LauncherPage::game);
    DrawSidebarPageItem(view, "MOD 管理", LauncherPage::mods);
    DrawSidebarPageItem(view, "MOD 开发", LauncherPage::development);
    DrawSidebarPageItem(view, "使用说明", LauncherPage::usage);

    ImGui::SetCursorPosY(ImGui::GetWindowHeight() - Px(86.0F));
    ImGui::TextDisabled("build %s", kPal4InjectBuildId);
}

bool DrawLaunchButton(bool disabled) {
    ImGui::BeginDisabled(disabled);
    ImGui::PushStyleColor(ImGuiCol_Text, kChampagne);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.225F, 0.216F, 0.226F, 1.0F));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.283F, 0.271F, 0.291F, 1.0F));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.185F, 0.176F, 0.191F, 1.0F));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 9.0F * AccentScale());
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0F);
    const bool pressed = ImGui::Button("启动游戏 [Start]", ImVec2(Px(164.0F), Px(38.0F)));
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(4);
    if (!disabled && ImGui::IsItemVisible()) {
        DrawFlowingBorder(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), true,
            ImGui::IsItemHovered() || ImGui::IsItemFocused());
    }
    ImGui::EndDisabled();
    return pressed;
}

constexpr std::array kLauncherImages{
    ImGuiImageResource{IDR_SUPPORT_QQ_JPEG, {184, 727, 1100, 1643}},
};

bool DrawLauncherFrame(const std::span<void* const> images, void* const context) {
    auto* const view = static_cast<LauncherViewState*>(context);
    if (!view || !view->launcher) {
        return false;
    }
    UpdateDirectoryTask(view);
    if (view->cancel_update.valid() &&
        view->cancel_update.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        view->cancel_update.get();
    }
    const auto update_phase = view->updater->Snapshot().phase;
    const bool updating = view->cancel_update.valid() || IsUpdateBusy(update_phase);
    if (!updating && !view->directory_task.valid()) UpdateLauncherGlobalGamepadActions(view);
    UpdateLauncherGamepadHierarchy(view);

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::Begin(
        "PAL4Plus (P4P) Launcher",
        nullptr,
        ImGuiWindowFlags_NoDecoration |
            ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoSavedSettings);

    ImGui::BeginChild("sidebar", ImVec2(Px(190.0F), -Px(58.0F)), ImGuiChildFlags_Borders);
    DrawSidebar(view);
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("content", ImVec2(0.0F, -Px(58.0F)), ImGuiChildFlags_Borders);
    if (view->focus_content) {
        FocusCurrentWindowFirstItem();
        view->focus_content = false;
    }
    switch (view->page) {
    case LauncherPage::game:
        DrawGamePage(view);
        break;
    case LauncherPage::mods: {
        if (DrawModsPage(view->launcher->game_exe, view->open_mod_catalog, view->launcher->display)) {
            auto& state = *view->launcher;
            RefreshLauncherMonitors(state);
            state.display_feedback = SetPrimaryHdResolution(state)
                ? "已按主屏幕宽度设置 16:9 分辨率。保存启动设置或启动游戏后生效。"
                : "无法获取可用的主屏幕宽度，请手动选择 16:9 分辨率。";
            view->page = LauncherPage::game;
            EnterLauncherContent(view);
            ImGui::SetScrollY(0.0F);
        }
        break;
    }
    case LauncherPage::development:
        DrawDevelopmentPage(images.front());
        break;
    case LauncherPage::usage:
        DrawUsagePage();
        break;
    }
    ImGui::EndChild();

    ImGui::Separator();
    const bool game_selected = !view->launcher->game_exe.empty();
    if (game_selected) {
        const auto settings_path = PathText(pal4::inject::InstalledModsDirectory(view->launcher->game_exe.parent_path()));
        ImGui::TextDisabled("配置：%s", settings_path.c_str());
    } else {
        ImGui::TextDisabled("请先使用安装器安装 PAL4Mods");
    }
    ImGui::SameLine(ImGui::GetWindowWidth() - Px(310.0F));
    if (ImGui::Button("退出 [Back]", ImVec2(Px(128.0F), Px(38.0F)))) {
        view->keep_open = false;
    }
    ImGui::SameLine();
    if (DrawLaunchButton(!game_selected || updating || view->directory_task.valid() || ModTransferRunning())) {
        view->launcher->accepted = true;
        view->keep_open = false;
    }
    ImGui::End();
    update::SignalReady();
    return view->keep_open;
}

}  // namespace

bool RunLauncherUi(
    LauncherUiState* const state,
    std::wstring* const error) {
    if (!state) {
        if (error) {
            *error = L"Launcher UI state is null.";
        }
        return false;
    }
    update::Client updater(state->manager_directory, kPal4InjectVersion);
    LauncherViewState view{};
    view.launcher = state;
    view.updater = &updater;
    switch (state->start_page) {
    case LauncherStartPage::game:
        view.page = LauncherPage::game;
        break;
    case LauncherStartPage::installed_mods:
    case LauncherStartPage::official_catalog:
        view.page = LauncherPage::mods;
        view.open_mod_catalog = state->start_page == LauncherStartPage::official_catalog;
        break;
    case LauncherStartPage::development:
        view.page = LauncherPage::development;
        break;
    case LauncherStartPage::usage:
        view.page = LauncherPage::usage;
        break;
    }
    return RunImGuiHost(
        kLauncherWindowTitle,
        1240,
        720,
        kLauncherImages,
        &DrawLauncherFrame,
        &view,
        &ReleaseModsPage,
        error);
}

}  // namespace pal4::inject::launcher
