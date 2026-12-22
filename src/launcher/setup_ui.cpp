#include "setup_ui.h"

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <future>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "imgui_host.h"
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include "game_detection.h"
#include "imgui.h"
#include "pal4inject/mod_runtime_check.h"
#include "setup_engine.h"

namespace pal4::inject::launcher {
namespace {
namespace fs = std::filesystem;

constexpr ImVec4 kAccent{0.96F, 0.78F, 0.49F, 1.0F};
constexpr ImVec4 kMuted{0.73F, 0.72F, 0.77F, 1.0F};
constexpr ImVec4 kGood{0.55F, 0.83F, 0.71F, 1.0F};
constexpr ImVec4 kBad{1.0F, 0.56F, 0.54F, 1.0F};
constexpr auto kCpkPopup = "CPK 校验未通过";
constexpr auto kDllPopup = "确认备份并替换 DLL";
constexpr auto kRedistDownloadPopup = "下载 VC++ 运行库 (x86)";
constexpr auto kRedistRunPopup = "运行 vc_redist.x86.exe";

enum class Action { none, detect, scan, install, uninstall, download_redist };

struct JobResult {
    std::vector<GameLocation> locations;
    std::vector<CpkResult> cpks;
    bool dll_conflict = false;
    std::filesystem::path redist_path;
    std::string error;
};

struct SetupView {
    explicit SetupView(const fs::path& uninstall_path) : uninstall_root(uninstall_path) {}

    const fs::path uninstall_root;
    std::vector<GameLocation> locations;
    fs::path manual_directory;
    GameLocation selected{GamePlatform::manual, {}};
    std::vector<CpkResult> cpks;
    bool checked = false;
    bool tidy = false;
    bool dll_conflict = false;
    SetupOptions pending_dll;
    bool close_disabled = false;
    bool open = true;
    int outcome = 2;
    std::string notice;
    std::string error;
    Action action = Action::none;
    Msvcp140Runtime runtime = QueryMsvcp140Runtime();
    std::filesystem::path redist_path;
    std::filesystem::path pending_redist;
    bool request_redist_download = false;
    bool request_redist_run = false;

    std::mutex exchange;
    std::string progress_message;
    float fraction = -1.0F;
    std::vector<CpkResult> pending_rows;
    // Destroy/join the job before its shared progress state is destroyed.
    std::future<JobResult> job;
};

float Px(float value) { return value * ImGuiHostDpiScale(); }

void Wrapped(const ImVec4& color, const std::string& message) {
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::TextWrapped("%s", message.c_str());
    ImGui::PopStyleColor();
}

std::string DisplayPath(const fs::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

fs::path ChooseDirectory() {
    const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized)) throw std::runtime_error("无法打开游戏目录选择窗口。");
    struct Uninitialize { ~Uninitialize() { CoUninitialize(); } } uninitialize;
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(__uuidof(FileOpenDialog), nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(dialog.GetAddressOf())))) {
        throw std::runtime_error("无法打开游戏目录选择窗口。");
    }
    dialog->SetTitle(L"选择包含 gamedata 的原版游戏目录");
    dialog->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
    const auto status = dialog->Show(GetActiveWindow());
    if (status == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    Microsoft::WRL::ComPtr<IShellItem> selected;
    PWSTR path = nullptr;
    if (FAILED(status) || FAILED(dialog->GetResult(selected.GetAddressOf())) ||
        FAILED(selected->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        throw std::runtime_error("无法读取选中的游戏目录。");
    }
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owner(path, CoTaskMemFree);
    return path;
}

void SetProgress(SetupView& view, const std::string& message, float fraction) {
    const std::scoped_lock lock(view.exchange);
    view.progress_message = message;
    view.fraction = fraction;
}

template<class Work>
void StartJob(SetupView& view, Action action, const std::string& message, Work work) {
    view.error.clear();
    view.notice.clear();
    SetProgress(view, message, -1.0F);
    try {
        view.job = std::async(std::launch::async, [work = std::move(work)]() mutable {
            try {
                return work();
            } catch (const std::exception& problem) {
                JobResult result;
                result.error = problem.what();
                return result;
            }
        });
        view.action = action;
    } catch (const std::exception& problem) {
        view.error = problem.what();
        if (action == Action::install || action == Action::uninstall) view.outcome = 1;
    }
}

bool SameLocation(const GameLocation& first, const GameLocation& second) {
    return first.platform == second.platform && first.directory == second.directory;
}

void InvalidateDirectoryCheck(SetupView& view) {
    view.cpks.clear();
    view.checked = false;
    view.dll_conflict = false;
    view.error.clear();
    view.notice.clear();
    view.outcome = 2;
}

fs::path ChooseVcRedist() {
    const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized)) throw std::runtime_error("无法打开文件选择窗口。");
    struct Uninitialize { ~Uninitialize() { CoUninitialize(); } } uninitialize;
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(__uuidof(FileOpenDialog), nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(dialog.GetAddressOf())))) {
        throw std::runtime_error("无法打开文件选择窗口。");
    }
    dialog->SetTitle(L"选择 vc_redist.x86.exe");
    const COMDLG_FILTERSPEC filters[] = {
        {L"Microsoft Visual C++ 运行库安装程序", L"vc_redist.x86.exe"},
        {L"可执行文件", L"*.exe"},
    };
    dialog->SetFileTypes(2, filters);
    dialog->SetFileTypeIndex(1);
    dialog->SetOptions(FOS_FILEMUSTEXIST | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
    const auto status = dialog->Show(GetActiveWindow());
    if (status == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    Microsoft::WRL::ComPtr<IShellItem> selected;
    PWSTR path = nullptr;
    if (FAILED(status) || FAILED(dialog->GetResult(selected.GetAddressOf())) ||
        FAILED(selected->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        throw std::runtime_error("无法读取选中的文件路径。");
    }
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owner(path, CoTaskMemFree);
    return path;
}

void SelectDirectory(SetupView& view, const GameLocation& location) {
    if (SameLocation(view.selected, location)) return;
    view.selected = location;
    InvalidateDirectoryCheck(view);
}

void Detect(SetupView& view) {
    StartJob(view, Action::detect, "正在查找原版游戏目录…", [] {
        JobResult result;
        result.locations = DetectGames();
        return result;
    });
}

bool CanInstall(const SetupView& view) {
    return view.checked && !view.selected.directory.empty();
}

void Scan(SetupView& view) {
    view.cpks.clear();
    view.checked = false;
    view.dll_conflict = false;
    StartJob(view, Action::scan, "正在核对原版 CPK…", [&view, directory = view.selected.directory] {
        JobResult result;
        result.cpks = CheckGameCpks(directory, [&view](std::size_t completed, std::size_t total, const CpkResult& row) {
            const std::scoped_lock lock(view.exchange);
            view.pending_rows.push_back(row);
            view.progress_message = "正在检查 CPK：" + std::to_string(completed) + " / " + std::to_string(total);
            view.fraction = total ? static_cast<float>(completed) / static_cast<float>(total) : -1.0F;
        });
        result.dll_conflict = HasDllConflict(directory);
        return result;
    });
}

void Install(SetupView& view, SetupOptions options) {
    StartJob(view, Action::install, "正在准备安装…", [&view, options = std::move(options)] {
        InstallManager(options, [&view](const std::string& message, float fraction) {
            SetProgress(view, message, fraction);
        });
        return JobResult{};
    });
}

// A CPK decision never grants permission to replace a conflicting DLL.
void PrepareInstall(SetupView& view, bool accept_risk) {
    try {
        SetupOptions options{view.selected.directory, view.tidy, false, view.selected.platform, accept_risk, view.cpks};
        view.dll_conflict = HasDllConflict(options.directory);
        if (view.dll_conflict) {
            view.pending_dll = std::move(options);
            ImGui::OpenPopup(kDllPopup);
        } else {
            Install(view, std::move(options));
        }
    } catch (const std::exception& problem) {
        view.error = problem.what();
    }
}

void Uninstall(SetupView& view) {
    StartJob(view, Action::uninstall, "正在准备卸载…", [&view, root = view.uninstall_root] {
        UninstallManager(root, [&view](const std::string& message, float fraction) {
            SetProgress(view, message, fraction);
        });
        return JobResult{};
    });
}

void Poll(SetupView& view) {
    {
        const std::scoped_lock lock(view.exchange);
        for (auto& row : view.pending_rows) view.cpks.push_back(std::move(row));
        view.pending_rows.clear();
    }
    if (!view.job.valid() || view.job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    const auto action = std::exchange(view.action, Action::none);
    JobResult result = view.job.get();
    {
        const std::scoped_lock lock(view.exchange);
        if (!result.error.empty()) {
            for (auto& row : view.pending_rows) view.cpks.push_back(std::move(row));
        }
        view.pending_rows.clear();
    }
    if (!result.error.empty()) {
        view.error = std::move(result.error);
        if (action == Action::install || action == Action::uninstall) view.outcome = 1;
        return;
    }
    switch (action) {
    case Action::detect: {
        view.locations = std::move(result.locations);
        const GameLocation manual{GamePlatform::manual, view.manual_directory};
        if (!view.manual_directory.empty() && SameLocation(view.selected, manual)) break;
        const auto present = std::ranges::any_of(view.locations, [&](const GameLocation& location) {
            return SameLocation(view.selected, location);
        });
        if (!present) {
            if (!view.manual_directory.empty()) SelectDirectory(view, manual);
            else if (!view.locations.empty()) SelectDirectory(view, view.locations.front());
            else SelectDirectory(view, {GamePlatform::manual, {}});
        }
        break;
    }
    case Action::scan:
        view.cpks = std::move(result.cpks);
        view.checked = true;
        view.dll_conflict = result.dll_conflict;
        if (!CpkWarnings(view.cpks).empty())
            view.notice = "CPK 异常，游戏可能崩溃。点击「继续安装…」查看修复步骤或确认风险。";
        break;
    case Action::install:
        view.outcome = 0;
        view.notice = view.runtime.supports_dynamic_crt
            ? "安装完成。可打开 PAL4Mods 管理器。"
            : "安装完成。当前系统 VC++ 运行库低于 14.40，请先运行 vc_redist.x86.exe 再启动游戏。";
        break;
    case Action::download_redist:
        view.redist_path = std::move(result.redist_path);
        view.notice = "vc_redist.x86.exe 已下载并通过 Microsoft 签名校验，可点击「运行已下载的 vc_redist.x86.exe…」。";
        break;
    case Action::uninstall:
        view.outcome = 0;
        view.notice = "卸载完成，已还原安装前备份，用户数据保留。";
        break;
    case Action::none:
        break;
    }
}

// The displayed path is never used for selection. Measure in the active font
// so a Chinese directory and a Latin directory fit the same column at any DPI.
std::string CompactDirectory(const std::string& path, float width) {
    if (ImGui::CalcTextSize(path.c_str()).x <= width) return path;
    constexpr auto dots = "...";
    const float available = width - ImGui::CalcTextSize(dots).x;
    if (available <= 0.0F) return available == 0.0F ? dots : "";

    const auto* begin = path.c_str();
    const auto* end = begin + path.size();
    const auto slash = path.find_last_of("\\/");
    const float leaf = slash == path.npos ? 0.0F : ImGui::CalcTextSize(begin + slash, end).x;
    const float root = path.size() >= 3 && path[1] == ':' ? ImGui::CalcTextSize(begin, begin + 3).x : 0.0F;
    // Reserve enough space for the last directory when possible.
    const float head = std::min(available, std::max(root, std::min(available * 0.45F, available - leaf)));
    const char* split = begin;
    auto* font = ImGui::GetFont();
    const float size = ImGui::GetFontSize();
    // CalcTextSizeA treats its width limit as exclusive.
    const float used = font->CalcTextSizeA(size, std::nextafter(head, FLT_MAX), 0.0F, begin, end, &split).x;
    float remaining = available - used;
    auto* tail = end;
    while (tail > split) {
        auto* prev = tail - 1;
        while (prev > split && (static_cast<unsigned char>(*prev) & 0xc0) == 0x80) --prev;
        const float glyph = font->CalcTextSizeA(size, FLT_MAX, 0.0F, prev, tail).x;
        if (glyph > remaining) break;
        remaining -= glyph;
        tail = prev;
    }
    return std::string(begin, split) + dots + tail;
}

void DrawDirectory(SetupView& view) {
    ImGui::SeparatorText("原版游戏目录");
    const bool busy = view.job.valid() || view.outcome == 0;
    ImGui::BeginDisabled(busy);
    if (!view.locations.empty() || !view.manual_directory.empty()) {
        if (ImGui::BeginTable("##platforms", 2, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX)) {
            const auto label_width = std::max(ImGui::CalcTextSize("手动选择").x, ImGui::CalcTextSize("WeGame").x);
            ImGui::TableSetupColumn("平台", ImGuiTableColumnFlags_WidthFixed,
                                    ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + label_width);
            ImGui::TableSetupColumn("安装目录", ImGuiTableColumnFlags_WidthStretch);
            const auto draw_row = [&](const GameLocation& location) {
                const auto path = DisplayPath(location.directory);
                const auto label = location.platform == GamePlatform::cube ? "方块" : PlatformName(location.platform);
                const bool chosen = SameLocation(view.selected, location);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::PushID(static_cast<int>(location.platform));
                ImGui::PushID(path.c_str());
                if (ImGui::RadioButton(label.c_str(), chosen)) SelectDirectory(view, location);
                ImGui::PopID();
                ImGui::PopID();

                ImGui::TableSetColumnIndex(1);
                ImGui::AlignTextToFramePadding();
                const auto display = CompactDirectory(path, ImGui::GetContentRegionAvail().x);
                ImGui::TextColored(chosen ? kAccent : kMuted, "%s", display.c_str());
                if (!busy && ImGui::IsItemClicked()) SelectDirectory(view, location);
                if (display != path && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
                    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 40.0F);
                    ImGui::TextUnformatted(path.c_str());
                    ImGui::PopTextWrapPos();
                    ImGui::EndTooltip();
                }
            };
            for (const auto& location : view.locations) draw_row(location);
            if (!view.manual_directory.empty()) draw_row({GamePlatform::manual, view.manual_directory});
            ImGui::EndTable();
        }
    } else if (!view.job.valid()) {
        Wrapped(kMuted, "没有找到 Steam、方块游戏平台或 WeGame 的安装目录。可手动选择。");
    }
    if (ImGui::Button("选择目录…")) {
        try {
            const auto directory = ChooseDirectory();
            if (!directory.empty()) {
                view.manual_directory = directory;
                view.selected = {GamePlatform::manual, directory};
                InvalidateDirectoryCheck(view);
            }
        } catch (const std::exception& problem) {
            view.error = problem.what();
        }
    }
    if (ImGui::GetContentRegionAvail().x >= Px(255.0F)) ImGui::SameLine();
    if (ImGui::Button("重新检测平台")) {
        InvalidateDirectoryCheck(view);
        Detect(view);
    }
    ImGui::EndDisabled();
}

ImVec4 CpkColor(CpkStatus status) {
    switch (status) {
    case CpkStatus::original: return kGood;
    case CpkStatus::extra: return kMuted;
    default: return kBad;
    }
}

void DrawCpkDetails(const SetupView& view) {
    ImGui::SeparatorText("CPK 检查结果");
    if (view.cpks.empty()) {
        Wrapped(kMuted, "逐个校验游戏资源。若发现异常，建议先在游戏平台修复。");
        return;
    }
    const auto original = std::ranges::count(view.cpks, CpkStatus::original, &CpkResult::status);
    const auto extra = std::ranges::count(view.cpks, CpkStatus::extra, &CpkResult::status);
    const auto faults = static_cast<std::ptrdiff_t>(view.cpks.size()) - original - extra;
    ImGui::TextColored(faults ? kBad : kGood, "原版 %td   异常 %td   额外 %td", original, faults, extra);
    if (!ImGui::BeginTable("##cpks", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) return;
    ImGui::TableSetupColumn("资源文件", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("状态", ImGuiTableColumnFlags_WidthFixed, Px(112.0F));
    ImGui::TableHeadersRow();
    for (const auto& row : view.cpks) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        Wrapped(ImGui::GetStyleColorVec4(ImGuiCol_Text), row.name);
        if ((!row.expected_sha256.empty() || !row.actual_sha256.empty()) && ImGui::BeginItemTooltip()) {
            if (!row.expected_sha256.empty()) ImGui::Text("原版 SHA-256：%s", row.expected_sha256.c_str());
            if (!row.actual_sha256.empty()) ImGui::Text("当前 SHA-256：%s", row.actual_sha256.c_str());
            ImGui::EndTooltip();
        }
        ImGui::TableNextColumn();
        Wrapped(CpkColor(row.status), CpkStatusName(row.status));
    }
    ImGui::EndTable();
}

void DrawOptions(SetupView& view) {
    ImGui::SeparatorText("安装选项");
    ImGui::BeginDisabled(view.job.valid() || view.outcome == 0);
    ImGui::Checkbox("清爽目录", &view.tidy);
    ImGui::EndDisabled();
    Wrapped(kMuted, "勾选后将多余文件收纳到 mods/rootelse，卸载时还原。");
    Wrapped(kMuted, "安装会从 Gitee 下载 PAL4.exe，校验后替换，原文件保留备份。");
    if (view.dll_conflict && view.outcome != 0) {
        Wrapped(kAccent, "检测到 DLL 冲突（d3d9.dll 或 mods/modhost.dll）。安装前需明确同意备份并替换。");
    }
}

void DrawRuntimeCheck(SetupView& view) {
    if (!view.uninstall_root.empty() || view.runtime.supports_dynamic_crt) return;
    ImGui::SeparatorText("VC++ 运行库检查");
    std::string detected = "未找到 msvcp140.dll";
    if (view.runtime.found) {
        detected = view.runtime.version.empty()
            ? "无法读取 msvcp140.dll 版本"
            : "msvcp140.dll " + view.runtime.version;
    }
    Wrapped(kBad, "当前系统 " + detected + "，低于 14.40.33807.0。依赖动态 CRT 的原生 MOD"
                   "（如对白音量 1.3.0）会被宿主拒绝加载并提示更新运行库。建议安装 "
                   "Microsoft Visual C++ 2015–2022 Redistributable (x86)。");
    ImGui::BeginDisabled(view.job.valid());
    if (ImGui::Button("下载 vc_redist.x86.exe…")) view.request_redist_download = true;
    if (ImGui::GetContentRegionAvail().x >= Px(330.0F)) ImGui::SameLine();
    std::error_code redist_error;
    const bool have_download = !view.redist_path.empty() &&
        fs::is_regular_file(view.redist_path, redist_error) && !redist_error;
    if (ImGui::Button(have_download ? "运行已下载的 vc_redist.x86.exe…"
                                    : "选择并运行 vc_redist.x86.exe…")) {
        try {
            auto path = have_download ? view.redist_path : ChooseVcRedist();
            if (!path.empty()) {
                view.pending_redist = std::move(path);
                view.request_redist_run = true;
            }
        } catch (const std::exception& problem) {
            view.error = problem.what();
        }
    }
    ImGui::EndDisabled();
    if (have_download) Wrapped(kMuted, "已下载：" + DisplayPath(view.redist_path));
}

void LaunchManager(SetupView& view) {
    const auto& directory = view.selected.directory;
    const auto launcher = directory / L"PAL4Mods.exe";
    const auto result = ShellExecuteW(GetActiveWindow(), L"open", launcher.c_str(), nullptr,
                                      directory.c_str(), SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(result) <= 32) {
        view.error = "无法打开 PAL4Mods 管理器。可在游戏目录手动打开 PAL4Mods.exe。";
    } else {
        view.open = false;
    }
}

void UpdateTitleBarClose(SetupView& view, const ImGuiViewport& viewport) {
    const bool busy = view.action == Action::install || view.action == Action::uninstall;
    if (view.close_disabled == busy) return;
    const auto window = static_cast<HWND>(viewport.PlatformHandleRaw);
    if (const auto menu = GetSystemMenu(window, FALSE)) {
        EnableMenuItem(menu, SC_CLOSE, MF_BYCOMMAND | (busy ? MF_GRAYED : MF_ENABLED));
        DrawMenuBar(window);
        view.close_disabled = busy;
    }
}

bool AccentButton(const char* label) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.48F, 0.34F, 0.18F, 1.0F));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.62F, 0.44F, 0.22F, 1.0F));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.41F, 0.28F, 0.14F, 1.0F));
    const bool pressed = ImGui::Button(label, ImVec2(0, Px(40.0F)));
    ImGui::PopStyleColor(3);
    return pressed;
}

void DrawProgress(const SetupView& view, const std::string& message, float fraction) {
    if (view.job.valid()) {
        Wrapped(kAccent, message);
        ImGui::ProgressBar(fraction < 0.0F ? -static_cast<float>(ImGui::GetTime()) : std::clamp(fraction, 0.0F, 1.0F),
                           ImVec2(-1.0F, Px(11.0F)), "");
    } else if (!view.error.empty()) {
        Wrapped(kBad, view.error);
    } else if (!view.notice.empty()) {
        Wrapped(view.outcome == 0 ? kGood : kAccent, view.notice);
    }
}

void DrawActions(SetupView& view) {
    if (view.outcome == 0) {
        if (view.uninstall_root.empty()) {
            if (AccentButton("打开 PAL4Mods")) LaunchManager(view);
            ImGui::SameLine();
        }
        if (ImGui::Button("完成", ImVec2(0, Px(40.0F)))) view.open = false;
        return;
    }

    ImGui::BeginDisabled(view.job.valid());
    if (!view.uninstall_root.empty()) {
        if (AccentButton("卸载并还原")) Uninstall(view);
    } else if (CanInstall(view)) {
        const bool risk = !CpkWarnings(view.cpks).empty();
        if (AccentButton(risk ? "继续安装…" : "安装 PAL4Mods")) {
            if (risk) ImGui::OpenPopup(kCpkPopup);
            else PrepareInstall(view, false);
        }
        if (ImGui::GetContentRegionAvail().x >= Px(375.0F)) ImGui::SameLine();
        if (ImGui::Button("重新检查", ImVec2(0, Px(40.0F)))) Scan(view);
    } else {
        ImGui::BeginDisabled(view.selected.directory.empty());
        if (AccentButton(view.checked ? "重新检查 CPK" : "检查原版 CPK")) Scan(view);
        ImGui::EndDisabled();
    }
    ImGui::EndDisabled();
    if (!view.job.valid()) {
        if (ImGui::GetContentRegionAvail().x >= Px(375.0F) || !view.uninstall_root.empty()) ImGui::SameLine();
        if (ImGui::Button("关闭", ImVec2(0, Px(40.0F)))) view.open = false;
    }
}

bool ConfirmCpkRisk(const SetupView& view) {
    const auto viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5F, 0.5F));
    ImGui::SetNextWindowSize(ImVec2((std::min)(Px(560.0F), viewport->Size.x * 0.92F), 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal(kCpkPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return false;

    Wrapped(kBad, "以下游戏资源与原版不符或无法读取，继续安装后游戏可能崩溃。");
    const auto warnings = CpkWarnings(view.cpks);
    const auto height = ImGui::CalcTextSize(warnings.c_str(), nullptr, false, ImGui::GetContentRegionAvail().x).y;
    const auto limit = (std::min)(Px(120.0F), viewport->Size.y * 0.25F);
    if (height > limit) ImGui::BeginChild("##cpk_risks", ImVec2(0, limit));
    ImGui::TextWrapped("%s", warnings.c_str());
    if (height > limit) ImGui::EndChild();
    ImGui::Separator();
    Wrapped(kAccent, CpkRepairAdvice(view.selected.platform));
    Wrapped(kMuted, "安装器不会改动 CPK。平台修复完成后，请点击「重新检查」。");
    ImGui::Spacing();

    const bool back = AccentButton("返回修复");
    ImGui::SetItemDefaultFocus();
    constexpr auto proceed = "接受崩溃风险并继续安装";
    const auto button_width = ImGui::CalcTextSize(proceed).x + ImGui::GetStyle().FramePadding.x * 2;
    if (ImGui::GetContentRegionAvail().x >= ImGui::GetItemRectSize().x + ImGui::GetStyle().ItemSpacing.x + button_width)
        ImGui::SameLine();
    const bool accepted = ImGui::Button(proceed, ImVec2(0, Px(40.0F)));
    if (back || accepted || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return accepted;
}

bool Confirm(const char* title, const char* text, const char* button) {
    const auto viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5F, 0.5F));
    ImGui::SetNextWindowSize(ImVec2((std::min)(Px(510.0F), viewport->Size.x * 0.92F), 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return false;
    ImGui::TextWrapped("%s", text);
    ImGui::Spacing();
    const bool accepted = AccentButton(button);
    ImGui::SameLine();
    if (ImGui::Button("取消", ImVec2(0, Px(40.0F))) || accepted) ImGui::CloseCurrentPopup();
    ImGui::SetItemDefaultFocus();
    ImGui::EndPopup();
    return accepted;
}

bool DrawSetupFrame(std::span<void* const>, void* context) {
    auto& view = *static_cast<SetupView*>(context);
    Poll(view);
    const bool uninstall = !view.uninstall_root.empty();
    std::string progress;
    float fraction = -1.0F;
    {
        const std::scoped_lock lock(view.exchange);
        progress = view.progress_message;
        fraction = view.fraction;
    }

    const auto viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(viewport->Size);
    ImGui::Begin("##setup", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PushFont(nullptr, 27.0F);
    Wrapped(kAccent, uninstall ? "卸载 PAL4Mods" : "安装 PAL4Mods");
    ImGui::PopFont();
    Wrapped(kMuted, uninstall ? "还原安装前的游戏文件，保留玩家存档与 MOD 数据。"
                             : "为《仙剑奇侠传四》原版 RW 1.1 安装 MOD 管理器。");
    ImGui::Spacing();

    // Keep actions visible at ordinary sizes, but allow the entire window to
    // scroll on small/high-DPI desktops instead of clipping the footer.
    const bool pin_actions = ImGui::GetContentRegionAvail().y > Px(340.0F) &&
        ImGui::GetContentRegionAvail().x > Px(590.0F);
    if (pin_actions) ImGui::BeginChild("##details", ImVec2(0.0F, -Px(135.0F)), ImGuiChildFlags_Borders);
    if (uninstall) {
        ImGui::SeparatorText("卸载位置");
        Wrapped(kMuted, DisplayPath(view.uninstall_root));
    } else {
        DrawDirectory(view);
        DrawOptions(view);
        DrawRuntimeCheck(view);
        DrawCpkDetails(view);
    }
    if (pin_actions) ImGui::EndChild();

    ImGui::Separator();
    DrawProgress(view, progress, fraction);
    DrawActions(view);
    if (ConfirmCpkRisk(view)) PrepareInstall(view, true);
    if (Confirm(kDllPopup, "检测到 DLL 冲突（d3d9.dll 或 mods/modhost.dll）。安装器会先备份，再替换为 PAL4Mods 的 DLL。仍要继续吗？", "备份并安装")) {
        view.pending_dll.replace_dll = true;
        Install(view, std::move(view.pending_dll));
    }
    if (std::exchange(view.request_redist_download, false)) ImGui::OpenPopup(kRedistDownloadPopup);
    if (ImGui::BeginPopupModal(kRedistDownloadPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushTextWrapPos(Px(440.0F));
        ImGui::TextUnformatted("将从 Microsoft 官方地址下载最新 Microsoft Visual C++ 2015–2022 "
                               "Redistributable (x86)（vc_redist.x86.exe）到临时目录：");
        ImGui::PopTextWrapPos();
        Wrapped(kMuted, DisplayPath(VcRedistTargetPath()));
        Wrapped(kMuted, "下载完成后会校验 Microsoft 数字签名，不会自动运行或静默安装；是否继续下载？");
        if (AccentButton("下载")) {
            ImGui::CloseCurrentPopup();
            StartJob(view, Action::download_redist, "正在准备下载 vc_redist.x86.exe…", [&view] {
                JobResult result;
                result.redist_path = DownloadVcRedist([&view](const std::string& message, float fraction) {
                    SetProgress(view, message, fraction);
                });
                return result;
            });
        }
        ImGui::SameLine();
        if (ImGui::Button("取消", ImVec2(0, Px(40.0F)))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (std::exchange(view.request_redist_run, false)) ImGui::OpenPopup(kRedistRunPopup);
    if (ImGui::BeginPopupModal(kRedistRunPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushTextWrapPos(Px(440.0F));
        ImGui::TextUnformatted("将以管理员权限运行 Microsoft Visual C++ 2015–2022 Redistributable (x86) 安装程序：");
        ImGui::PopTextWrapPos();
        Wrapped(kMuted, DisplayPath(view.pending_redist));
        Wrapped(kMuted, "不会静默安装，安装过程由 Windows 安装程序界面控制；是否继续？");
        if (AccentButton("运行安装程序")) {
            ImGui::CloseCurrentPopup();
            try {
                RunVcRedist(view.pending_redist);
                view.notice = "已启动 vc_redist.x86.exe。完成安装后请重新启动游戏。";
                view.error.clear();
            } catch (const std::exception& problem) {
                view.error = problem.what();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("取消", ImVec2(0, Px(40.0F)))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    UpdateTitleBarClose(view, *viewport);
    ImGui::End();
    return view.open;
}

}  // namespace

int RunSetupUi(const std::filesystem::path& uninstall_root) {
    SetupView view(uninstall_root);
    if (uninstall_root.empty()) Detect(view);
    std::wstring error;
    if (!RunImGuiHost(uninstall_root.empty() ? L"PAL4Mods 安装器" : L"PAL4Mods 卸载器",
                      800, 640, {}, DrawSetupFrame, &view, nullptr, &error)) {
        MessageBoxW(nullptr, error.c_str(), L"PAL4Mods", MB_OK | MB_ICONERROR);
        return 1;
    }
    // The title bar can close the window while a background operation is in
    // flight. Finish the transaction and return its real outcome before exit.
    if (view.job.valid() && (view.action == Action::install || view.action == Action::uninstall)) {
        view.job.wait();
        Poll(view);
    }
    return view.outcome;
}

}  // namespace pal4::inject::launcher
