#include "launcher_ui.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <future>
#include <string>
#include <string_view>
#include <utility>

#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_host.h"
#include "launcher_mods_page.h"
#include "update_client.h"
#include "update_installer.h"
#include "pal4inject/product_identity.h"
#include "pal4inject_build_info.h"

namespace pal4::inject::launcher {
namespace {

enum class LauncherPage {
    game = 0,
    mods,
    bug_report,
};

enum class LauncherNavigationRegion {
    sidebar = 0,
    content,
};

struct LauncherViewState {
    LauncherUiState* launcher = nullptr;
    update::Client* updater = nullptr;
    std::future<void> cancel_update;
    OpenBugReportCallback open_bug_report = nullptr;
    SelectGameCallback select_game = nullptr;
    LauncherPage page = LauncherPage::game;
    LauncherNavigationRegion navigation_region =
        LauncherNavigationRegion::sidebar;
    bool open_mod_catalog = false;
    bool focus_sidebar = false;
    bool focus_content = false;
    bool keep_open = true;
    std::array<char, 256> bug_title{};
    std::array<char, 2048> bug_description{};
    bool include_crash_report = false;
    bool include_runtime_log = false;
    bool diagnostics_consent = false;
    std::string bug_report_status;
};

LauncherPage StepLauncherPage(
    const LauncherPage page,
    const int delta) noexcept {
    constexpr int kPageCount =
        static_cast<int>(LauncherPage::bug_report) + 1;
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

void DrawPathRow(const char* const label, const std::filesystem::path& path) {
    ImGui::TextDisabled("%s", label);
    ImGui::SameLine(105.0F);
    const auto text = PathText(path);
    ImGui::TextUnformatted(text.c_str());
}

void ApplyResolution(GameDisplayConfig* const config, const Resolution& resolution) {
    if (!config) {
        return;
    }
    config->width = resolution.width;
    config->height = resolution.height;
}

void DrawResolutionCombo(
    const char* const label,
    const char* const id,
    GameDisplayConfig* const config,
    const std::vector<Resolution>& resolutions) {
    const std::string preview =
        std::to_string(config->width) + " × " + std::to_string(config->height);
    ImGui::TextUnformatted(label);
    ImGui::SameLine(135.0F);
    ImGui::SetNextItemWidth(520.0F);
    if (ImGui::BeginCombo(id, preview.c_str())) {
        for (const auto& resolution : resolutions) {
            const std::string item =
                std::to_string(resolution.width) + " × " + std::to_string(resolution.height);
            const bool selected =
                resolution.width == config->width && resolution.height == config->height;
            if (ImGui::Selectable(item.c_str(), selected)) {
                ApplyResolution(config, resolution);
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
}

void DrawDisplayModeSetting(LauncherUiState* state) {
    ImGui::TextUnformatted("显示模式");
    ImGui::SameLine(135.0F);
    constexpr const char* modes[]{"普通窗口", "独占全屏"};
    ImGui::Combo("##display_mode", &state->display.fullscreen, modes, 2);
}

void DrawCustomResolution(LauncherUiState* const state) {
    ImGui::TextUnformatted("自定义分辨率");
    ImGui::SameLine(135.0F);
    ImGui::SetNextItemWidth(140.0F);
    ImGui::InputInt("##custom_width", &state->display.width, 0, 0);
    ImGui::SameLine();
    ImGui::TextUnformatted("×");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140.0F);
    ImGui::InputInt("##custom_height", &state->display.height, 0, 0);
    state->display.width = std::clamp(state->display.width, 320, 20000);
    state->display.height = std::clamp(state->display.height, 240, 20000);
}

void DrawVisualOptions(LauncherUiState* const state) {
    bool vsync = state->display.sync != 0;
    ImGui::TextUnformatted("画面选项");
    ImGui::SameLine(135.0F);
    if (ImGui::Checkbox("垂直同步", &vsync)) {
        state->display.sync = vsync ? 1 : 0;
    }
}

void DrawDisplaySettings(LauncherUiState* const state) {
    ImGui::BeginChild(
        "display_settings",
        ImVec2(0.0F, 300.0F),
        ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
    DrawDisplayModeSetting(state);
    DrawResolutionCombo(
        "常用分辨率", "##common_resolution",
        &state->display, state->common_resolutions);
    DrawResolutionCombo(
        "显示器支持", "##monitor_resolution",
        &state->display, state->display_resolutions);
    DrawCustomResolution(state);
    DrawVisualOptions(state);
    ImGui::EndChild();
}

void DrawGamePage(LauncherUiState* const state) {
    ImGui::TextUnformatted("游戏");
    ImGui::TextDisabled("本地游戏文件位置。");
    ImGui::Separator();

    ImGui::TextUnformatted("运行文件");
    ImGui::BeginChild("game_paths", ImVec2(0.0F, 105.0F), ImGuiChildFlags_Borders);
    DrawPathRow("游戏程序", state->game_exe);
    DrawPathRow("游戏配置", state->config_path);
    DrawPathRow("运行库", state->runtime_dll);
    ImGui::EndChild();
    ImGui::SeparatorText("游戏原生显示设置");
    DrawDisplaySettings(state);
}

std::string BuildVisibleBugReportBody(const LauncherViewState& view) {
    BugReportBodyOptions options{};
    options.description = view.bug_description.data();
    options.version = kPal4InjectVersion;
    options.build_id = kPal4InjectBuildId;
    options.include_crash_report = view.include_crash_report;
    options.include_runtime_log = view.include_runtime_log;
    return BuildBugReportBody(view.launcher->bug_report, options);
}

void DrawBugReportPage(LauncherViewState* const view, const HWND owner) {
    auto& report = view->launcher->bug_report;
    ImGui::TextUnformatted("反馈 Bug");
    ImGui::TextDisabled("整理诊断信息并打开预填的 Gitee Issue；最终提交仍由你在网页中确认。");
    ImGui::Separator();

    ImGui::TextUnformatted("Issue 标题");
    ImGui::SetNextItemWidth(-1.0F);
    ImGui::InputText("##bug_title", view->bug_title.data(), view->bug_title.size());
    ImGui::TextUnformatted("问题现象与复现步骤");
    ImGui::InputTextMultiline(
        "##bug_description",
        view->bug_description.data(),
        view->bug_description.size(),
        ImVec2(-1.0F, 65.0F));

    ImGui::Spacing();
    ImGui::TextUnformatted("诊断信息（提交前可预览）");
    if (report.HasCrashReport()) {
        ImGui::Checkbox("附带最新崩溃文本（已脱敏）", &view->include_crash_report);
        ImGui::TextDisabled("文件：%s", PathText(report.crash_report_path.filename()).c_str());
    } else {
        ImGui::TextDisabled("未检测到崩溃文本报告。");
    }
    if (report.HasRuntimeLog()) {
        ImGui::Checkbox("附带运行日志末尾（已脱敏）", &view->include_runtime_log);
    }
    if (!report.crash_dump_path.empty()) {
        ImGui::TextDisabled("检测到 minidump，但第一版不会读取或上传该文件。");
    }

    const bool includes_diagnostics = view->include_crash_report || view->include_runtime_log;
    if (includes_diagnostics) {
        ImGui::Checkbox(
            "我已检查下方预览，并同意将勾选的诊断信息发送给 Gitee",
            &view->diagnostics_consent);
    } else {
        view->diagnostics_consent = false;
    }

    const std::string body = BuildVisibleBugReportBody(*view);
    ImGui::TextUnformatted("提交内容预览");
    ImGui::BeginChild("bug_report_preview", ImVec2(0.0F, 60.0F), ImGuiChildFlags_Borders);
    ImGui::TextWrapped("%s", body.c_str());
    ImGui::EndChild();

    const bool can_open = view->bug_title[0] != '\0' &&
        (!includes_diagnostics || view->diagnostics_consent);
    ImGui::BeginDisabled(!can_open);
    if (ImGui::Button("复制内容并打开 Gitee", ImVec2(220.0F, 38.0F)) &&
        view->open_bug_report) {
        std::wstring error;
        if (view->open_bug_report(owner, view->bug_title.data(), body, &error)) {
            view->bug_report_status =
                "已打开 Gitee，并把完整内容复制到剪贴板。请检查网页内容后手动提交。";
        } else {
            view->bug_report_status = "打开失败：" + Utf8FromWide(error);
        }
    }
    ImGui::EndDisabled();
    if (!can_open && includes_diagnostics) {
        ImGui::SameLine();
        ImGui::TextDisabled("请先确认诊断信息授权");
    }
    if (!view->bug_report_status.empty()) {
        ImGui::TextWrapped("%s", view->bug_report_status.c_str());
    }
}

void DrawSidebarPageItem(
    LauncherViewState* const view,
    const char* const label,
    const LauncherPage page) {
    if (ImGui::Selectable(
            label,
            view->page == page,
            0,
            ImVec2(0.0F, 38.0F))) {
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
    ImGui::SetNextWindowSize(ImVec2(580.0F, 430.0F), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("更新 PAL4Plus", nullptr, ImGuiWindowFlags_NoResize)) return;
    ImGui::Text("当前版本 %s  →  新版本 %s", kPal4InjectVersion, status.version.c_str());
    ImGui::Separator();
    ImGui::BeginChild("update_notes", ImVec2(0.0F, 210.0F), ImGuiChildFlags_Borders);
    ImGui::TextWrapped("%s", status.notes.empty() ? "此版本未提供更新说明。" : status.notes.c_str());
    ImGui::EndChild();
    if (!status.message.empty()) ImGui::TextWrapped("%s", status.message.c_str());
    if (status.phase == update::Phase::downloading) ImGui::ProgressBar(status.progress);
    if (view->cancel_update.valid()) {
        ImGui::TextDisabled("正在取消更新…");
    } else if (status.phase == update::Phase::available || status.phase == update::Phase::failed) {
        ImGui::TextWrapped("更新前保存当前设置，完成后重新打开启动器。游戏存档将保留。");
        if (ImGui::Button(status.phase == update::Phase::failed ? "重试更新" : "更新并重启", ImVec2(150, 32)))
            view->updater->Download();
        ImGui::SameLine();
        if (ImGui::Button("稍后", ImVec2(90, 32))) ImGui::CloseCurrentPopup();
    } else if (status.phase == update::Phase::ready) {
        view->launcher->update_stage = view->updater->TakeReadyStage();
        view->keep_open = false;
    } else if (IsUpdateBusy(status.phase)) {
        if (ImGui::Button("取消更新", ImVec2(150, 32))) {
            view->cancel_update = std::async(std::launch::async, [updater = view->updater] {
                updater->Cancel();
            });
        }
    }
    ImGui::EndPopup();
}

void DrawSidebar(LauncherViewState* const view) {
    ImGui::TextUnformatted("PAL4Plus");
    ImGui::SameLine();
    ImGui::TextDisabled("P4P");
    ImGui::TextDisabled("%s", kPal4InjectVersion);
    const auto update_status = view->updater->Snapshot();
    if (!update_status.version.empty() && update_status.phase != update::Phase::checking &&
        update_status.phase != update::Phase::idle) {
        ImGui::SameLine();
        const float size = ImGui::GetFontSize() + 6.0F;
        if (ImGui::Button("##update_available", ImVec2(size, size))) {
            ImGui::OpenPopup("更新 PAL4Plus");
        }
        const auto min = ImGui::GetItemRectMin();
        const auto max = ImGui::GetItemRectMax();
        const float cx = (min.x + max.x) * 0.5F;
        auto* draw = ImGui::GetWindowDrawList();
        const auto color = ImGui::GetColorU32(ImGuiCol_Text);
        draw->AddTriangleFilled(ImVec2(cx, min.y + 4), ImVec2(cx - 5, min.y + 10), ImVec2(cx + 5, min.y + 10), color);
        draw->AddLine(ImVec2(cx, min.y + 9), ImVec2(cx, max.y - 6), color, 2.0F);
        draw->AddLine(ImVec2(min.x + 5, max.y - 4), ImVec2(max.x - 5, max.y - 4), color, 2.0F);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("发现新版 %s，点击更新", update_status.version.c_str());
    }
    DrawUpdateDialog(view);
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    DrawSidebarPageItem(view, "游戏", LauncherPage::game);
    DrawSidebarPageItem(view, "MODs", LauncherPage::mods);
    const char* const bug_report_label = view->launcher->bug_report.HasCrashReport()
        ? "反馈 Bug（发现崩溃）"
        : "反馈 Bug";
    DrawSidebarPageItem(view, bug_report_label, LauncherPage::bug_report);

    ImGui::SetCursorPosY(ImGui::GetWindowHeight() - 86.0F);
    ImGui::TextDisabled("build %s", kPal4InjectBuildId);
}

bool DrawLauncherFrame(const HWND hwnd, void* const context) {
    auto* const view = static_cast<LauncherViewState*>(context);
    if (!view || !view->launcher) {
        return false;
    }
    if (view->cancel_update.valid() &&
        view->cancel_update.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        view->cancel_update.get();
    }
    const auto update_phase = view->updater->Snapshot().phase;
    const bool updating = view->cancel_update.valid() || IsUpdateBusy(update_phase);
    if (!updating) UpdateLauncherGlobalGamepadActions(view);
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

    ImGui::BeginChild("sidebar", ImVec2(190.0F, -58.0F), ImGuiChildFlags_Borders);
    DrawSidebar(view);
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("content", ImVec2(0.0F, -58.0F), ImGuiChildFlags_Borders);
    if (view->focus_content) {
        FocusCurrentWindowFirstItem();
        view->focus_content = false;
    }
    switch (view->page) {
    case LauncherPage::game:
        DrawGamePage(view->launcher);
        break;
    case LauncherPage::mods: {
        auto selected = view->launcher->game_exe;
        DrawModsPage(selected, view->open_mod_catalog);
        if (selected != view->launcher->game_exe && view->select_game) {
            view->select_game(view->launcher, selected);
        }
        break;
    }
    case LauncherPage::bug_report:
        DrawBugReportPage(view, hwnd);
        break;
    }
    ImGui::EndChild();

    ImGui::Separator();
    const auto settings_path = PathText(view->launcher->game_exe.parent_path() / "pal4_inject/mods");
    ImGui::TextDisabled("配置：%s", settings_path.c_str());
    ImGui::SameLine(ImGui::GetWindowWidth() - 310.0F);
    if (ImGui::Button("退出 [Back]", ImVec2(128.0F, 38.0F))) {
        view->keep_open = false;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(updating);
    if (ImGui::Button("启动游戏 [Start]", ImVec2(164.0F, 38.0F))) {
        view->launcher->accepted = true;
        view->keep_open = false;
    }
    ImGui::EndDisabled();
    ImGui::End();
    update::SignalReady();
    return view->keep_open;
}

}  // namespace

bool RunLauncherUi(
    LauncherUiState* const state,
    const OpenBugReportCallback open_bug_report,
    const SelectGameCallback select_game,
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
    view.open_bug_report = open_bug_report;
    view.select_game = select_game;
    view.page = state->start_page == LauncherStartPage::game ? LauncherPage::game : LauncherPage::mods;
    view.open_mod_catalog = state->start_page == LauncherStartPage::official_catalog;
    view.include_crash_report = state->bug_report.HasCrashReport();
    std::snprintf(
        view.bug_title.data(),
        view.bug_title.size(),
        "[Bug] PAL4Plus (P4P) %s 崩溃反馈",
        kPal4InjectVersion);
    return RunImGuiHost(
        kLauncherWindowTitle,
        1060,
        720,
        &DrawLauncherFrame,
        &view,
        error);
}

}  // namespace pal4::inject::launcher
