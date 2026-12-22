#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include "update_installer.h"

#include "launcher_ui.h"
#include "game_detection.h"
#include "steam_session.h"
#include "bundled_mods.h"
#include "mod_cli.h"
#include "../mods/game_profile.h"
#include "../mods/store.h"
#include "pal4inject/display_scaling.h"
#include "pal4inject/dpi_override.h"
#include "pal4inject/dpi_awareness.h"
#include "pal4inject/hook_inventory.h"
#include "pal4inject/inject_feature_catalog.h"
#include "pal4inject/inject_settings.h"
#include "pal4inject/launcher.h"
#include "pal4inject/product_identity.h"
#include "pal4inject/runtime_paths.h"
#include "pal4inject_build_info.h"

namespace {

using Resolution = pal4::inject::launcher::Resolution;
using pal4::inject::launcher::GameDisplayConfig;
using pal4::inject::launcher::LoadGameConfig;
using pal4::inject::launcher::SaveGameConfig;
using LauncherUiState = pal4::inject::launcher::LauncherUiState;
using LauncherStartPage = pal4::inject::launcher::LauncherStartPage;
using MonitorDisplayInfo = pal4::inject::launcher::MonitorDisplayInfo;

std::filesystem::path CurrentExecutableDirectory() {
    wchar_t buffer[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, 32768);
    return length == 0 || length >= 32768
        ? std::filesystem::current_path()
        : std::filesystem::path(std::wstring(buffer, length)).parent_path();
}

std::filesystem::path DefaultRuntimeDllPath() {
    const auto executable_directory = CurrentExecutableDirectory();
    const auto packaged_dll = pal4::inject::PackagedRuntimeDllPath(executable_directory);
    if (std::filesystem::exists(packaged_dll)) {
        return packaged_dll;
    }
    const auto legacy_dll = executable_directory / pal4::inject::kLegacyDataDirectoryName / "runtime.dll";
    return std::filesystem::exists(legacy_dll)
        ? legacy_dll
        : executable_directory / "runtime.dll";
}

void PrintUsage() {
    std::cout
        << "Usage: " << pal4::inject::kLauncherExecutableName
        << " (--game-root <path> | --exe <path>) "
        << "[--dll <path>] [--script-mode cs|csb] [--ready-timeout-ms <ms>] "
           "[--no-resume] [--background]\n";
}

void ShowGuiError(const std::wstring& error) {
    MessageBoxW(
        nullptr,
        error.empty() ? L"启动失败。" : error.c_str(),
        pal4::inject::kLauncherWindowTitle,
        MB_ICONERROR | MB_OK);
}

std::wstring WideFromUtf8(const std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const int required = MultiByteToWideChar(
        CP_UTF8,
        0,
        text.data(),
        static_cast<int>(text.size()),
        nullptr,
        0);
    if (required <= 0) {
        return std::wstring(text.begin(), text.end());
    }
    std::wstring result(static_cast<std::size_t>(required), L'\0');
    MultiByteToWideChar(
        CP_UTF8,
        0,
        text.data(),
        static_cast<int>(text.size()),
        result.data(),
        required);
    return result;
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

std::vector<Resolution> EnumerateDisplayResolutions(const wchar_t* const device_name) {
    std::set<Resolution> unique;
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    for (DWORD index = 0; EnumDisplaySettingsW(device_name, index, &mode); ++index) {
        const auto width = static_cast<int>(mode.dmPelsWidth);
        const auto height = static_cast<int>(mode.dmPelsHeight);
        if (width > 0 && height > 0) {
            unique.insert({width, height});
        }
    }
    return {unique.begin(), unique.end()};
}

BOOL CALLBACK AppendMonitorDisplayInfo(
    const HMONITOR monitor,
    HDC,
    LPRECT,
    const LPARAM parameter) {
    auto* monitors = reinterpret_cast<std::vector<MonitorDisplayInfo>*>(parameter);
    if (!monitors) {
        return FALSE;
    }
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) {
        return TRUE;
    }

    DISPLAY_DEVICEW display{};
    display.cb = sizeof(display);
    const bool has_display_name =
        EnumDisplayDevicesW(info.szDevice, 0, &display, 0) != FALSE;

    MonitorDisplayInfo entry{};
    entry.device_name = Utf8FromWide(info.szDevice);
    entry.display_name = has_display_name
        ? Utf8FromWide(display.DeviceString)
        : entry.device_name;
    entry.x = info.rcMonitor.left;
    entry.y = info.rcMonitor.top;
    // Monitor rectangles can use DPI-virtualized coordinates. The active mode
    // supplies the physical desktop dimensions regardless of DPI awareness.
    DEVMODEW desktop{};
    desktop.dmSize = sizeof(desktop);
    if (EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &desktop)) {
        entry.desktop_width = static_cast<int>(desktop.dmPelsWidth);
        entry.desktop_height = static_cast<int>(desktop.dmPelsHeight);
    }
    entry.primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
    entry.scale_percent = pal4::inject::ScalePercentFromDpi(
        pal4::inject::QueryMonitorDpi(monitor));
    entry.resolutions = EnumerateDisplayResolutions(info.szDevice);
    monitors->push_back(std::move(entry));
    return TRUE;
}

std::vector<MonitorDisplayInfo> EnumerateMonitorDisplays() {
    std::vector<MonitorDisplayInfo> monitors;
    EnumDisplayMonitors(
        nullptr,
        nullptr,
        &AppendMonitorDisplayInfo,
        reinterpret_cast<LPARAM>(&monitors));
    std::stable_sort(
        monitors.begin(),
        monitors.end(),
        [](const MonitorDisplayInfo& left, const MonitorDisplayInfo& right) {
            if (left.primary != right.primary) {
                return left.primary;
            }
            return left.x != right.x ? left.x < right.x : left.y < right.y;
        });
    return monitors;
}

// config.cfg stores the game window size. When the manager compensates for
// Windows display scaling it writes the scaled-down size there, so undo that
// conversion before showing the physical resolution selected in the UI.
void SnapToSupportedResolution(const LauncherUiState& state, GameDisplayConfig* const display) {
    if (state.monitors.empty()) {
        return;
    }
    const auto& monitor = [&]() -> const MonitorDisplayInfo& {
        if (state.host_display.borderless && !state.host_display.monitor.empty()) {
            for (const auto& candidate : state.monitors) {
                if (candidate.device_name == state.host_display.monitor) {
                    return candidate;
                }
            }
        }
        return state.monitors.front();
    }();
    for (const auto& resolution : monitor.resolutions) {
        if (std::abs(resolution.width - display->width) <= 1 &&
            std::abs(resolution.height - display->height) <= 1) {
            display->width = resolution.width;
            display->height = resolution.height;
            return;
        }
    }
}

void LoadInstalledGame(LauncherUiState* state) {
    const auto& root = state->manager_directory;
    state->game_exe = root / L"PAL4.exe";
    state->config_path = root / "config.cfg";
    const auto loaded_display = LoadGameConfig(state->config_path);
    state->display = loaded_display.value_or(GameDisplayConfig{});
    state->host_display = pal4::inject::LoadHostDisplaySettings(root);
    state->steam_install = !pal4::inject::launcher::SteamClientForGame(root).empty();
    if (!state->steam_install || state->host_display.large_address_aware)
        state->host_display.launch_via_steam = false;
    std::error_code config_error;
    if (loaded_display && state->host_display.legacy_config_scale != 100 &&
        std::filesystem::exists(state->config_path, config_error)) {
        state->display.width = pal4::inject::LogicalToPhysicalPixels(
            state->display.width, state->host_display.legacy_config_scale);
        state->display.height = pal4::inject::LogicalToPhysicalPixels(
            state->display.height, state->host_display.legacy_config_scale);
        SnapToSupportedResolution(*state, &state->display);
    }
    state->display_feedback.clear();
    state->show_custom_resolution = false;
}

bool ConfigureGuiLaunch(pal4::inject::LaunchOptions* const options, LauncherStartPage start_page, bool& via_steam) {
    LauncherUiState state{};
    state.start_page = start_page;
    state.manager_directory = CurrentExecutableDirectory();
    // Become DPI aware before enumerating monitors so per-monitor DPI queries
    // and monitor rectangles use physical pixels. RunImGuiHost reuses this.
    pal4::inject::DpiAwarenessMode dpi_mode = pal4::inject::DpiAwarenessMode::unknown;
    std::string dpi_error;
    pal4::inject::ApplyProcessDpiAwareness(&dpi_mode, &dpi_error);
    RefreshLauncherMonitors(state);
    std::error_code ec;
    if (std::filesystem::is_directory(state.manager_directory / "gamedata", ec) ||
        std::filesystem::is_regular_file(state.manager_directory / "mods/.pal4mods-setup/original/plan.json", ec)) {
        LoadInstalledGame(&state);
    }
    std::wstring error;
    if (!pal4::inject::launcher::RunLauncherUi(&state, &error)) {
        ShowGuiError(error);
        return false;
    }
    if (!state.update_stage.empty()) {
        try {
            pal4::inject::update::LaunchInstaller(state.manager_directory, state.update_stage);
        } catch (const std::exception& problem) {
            ShowGuiError(WideFromUtf8(problem.what()));
        }
        return false;
    }
    if (!state.accepted) {
        return false;
    }
    if (!std::filesystem::is_regular_file(state.game_exe)) {
        ShowGuiError(L"找不到 PAL4.exe，请使用安装器修复当前游戏目录。");
        return false;
    }
    if (!pal4::mods::IdentifyGame(state.game_exe)) {
        ShowGuiError(L"无法核对原版 RW 1.1 的文件指纹。请使用安装器修复游戏目录。");
        return false;
    }
    try {
        pal4::inject::launcher::ProvisionBundledMods(state.game_exe, state.manager_directory);
    } catch (const std::exception& problem) {
        ShowGuiError(WideFromUtf8(problem.what()));
        return false;
    }
    std::string install_error;
    if (!pal4::mods::InstallProxy(state.game_exe, state.manager_directory, install_error)) {
        ShowGuiError(WideFromUtf8(install_error));
        return false;
    }
    state.host_display.launch_via_steam = state.steam_install && state.host_display.launch_via_steam &&
        !state.host_display.large_address_aware;
    via_steam = state.host_display.launch_via_steam;
    if (!pal4::inject::launcher::SaveLauncherDisplaySettings(state, &error)) {
        ShowGuiError(error);
        return false;
    }
    try {
        options->executable_path = pal4::mods::LaunchExecutable(state.game_exe, state.host_display.large_address_aware);
    } catch (const std::exception& problem) {
        ShowGuiError(WideFromUtf8(problem.what()));
        return false;
    }
    if (!pal4::inject::SetGameDpiAwareness(options->executable_path, state.host_display.high_dpi, &error)) {
        ShowGuiError(error);
        return false;
    }
    return true;
}

}  // namespace

void pal4::inject::launcher::RefreshLauncherMonitors(LauncherUiState& state) {
    state.monitors = EnumerateMonitorDisplays();
}

int main(int argc, char** argv) {
    pal4::inject::LaunchOptions options;
    options.dll_path = DefaultRuntimeDllPath();
    int wide_count = 0;
    auto* wide_args = CommandLineToArgvW(GetCommandLineW(), &wide_count);
    const bool update_start = wide_count == 3 && std::wstring_view(wide_args[1]) == L"--update-ready";
    if (wide_count >= 2 && std::wstring_view(wide_args[1]) == L"--mod-tool") {
        const auto result = pal4::inject::launcher::RunModCli(
            wide_count - 2, wide_args + 2, CurrentExecutableDirectory());
        LocalFree(wide_args);
        return result;
    }
    if (wide_count == 3 && std::wstring_view(wide_args[1]) == L"--install-proxy") {
        const std::filesystem::path executable = wide_args[2];
        LocalFree(wide_args);
        std::string error;
        if (!pal4::mods::InstallProxy(executable, CurrentExecutableDirectory(), error)) {
            std::cerr << error << '\n';
            return 1;
        }
        return 0;
    }
    if (wide_count == 3 && std::wstring_view(wide_args[1]) == L"--apply-update") {
        const std::filesystem::path job = wide_args[2];
        LocalFree(wide_args);
        return pal4::inject::update::RunInstaller(job);
    }
    const std::wstring_view gui_arg = wide_count == 2 ? std::wstring_view(wide_args[1]) : std::wstring_view{};
    const auto start_page = gui_arg == L"--mods-catalog" ? LauncherStartPage::official_catalog :
        gui_arg == L"--mods" ? LauncherStartPage::installed_mods :
        gui_arg == L"--mod-development" ? LauncherStartPage::development :
        gui_arg == L"--usage" ? LauncherStartPage::usage : LauncherStartPage::game;
    if (update_start) pal4::inject::update::SetReadyEvent(wide_args[2]);
    if (wide_args) LocalFree(wide_args);
    const bool gui_mode = argc == 1 || update_start || start_page != LauncherStartPage::game;
    if (gui_mode && !update_start) {
        try {
            if (pal4::inject::update::RecoverInterruptedUpdate(CurrentExecutableDirectory())) return 0;
        } catch (const std::exception& error) {
            ShowGuiError(WideFromUtf8(error.what()));
            return 1;
        }
    }
    bool via_steam = false;
    if (gui_mode && !ConfigureGuiLaunch(&options, start_page, via_steam)) {
        return 0;
    }
    if (!gui_mode) {
        for (int index = 1; index < argc; ++index) {
            const std::string argument = argv[index];
            if (argument == "--game-root" && index + 1 < argc) {
                options.game_root = argv[++index];
            } else if (argument == "--exe" && index + 1 < argc) {
                options.executable_path = argv[++index];
            } else if (argument == "--dll" && index + 1 < argc) {
                options.dll_path = argv[++index];
            } else if (argument == "--script-mode" && index + 1 < argc) {
                if (!pal4::inject::TryParseScriptMode(argv[++index], &options.script_mode) ||
                    options.script_mode == pal4::inject::ScriptMode::inherit) {
                    std::cerr << "invalid --script-mode, expected cs or csb\n";
                    return 1;
                }
            } else if (argument == "--ready-timeout-ms" && index + 1 < argc) {
                options.ready_timeout_ms = static_cast<DWORD>(std::stoul(argv[++index]));
            } else if (argument == "--no-resume") {
                options.resume_after_ready = false;
            } else if (argument == "--background" || argument == "--minimized") {
                options.background_window = true;
            } else if (argument == "--arg" && index + 1 < argc) {
                options.child_args.push_back(argv[++index]);
            } else {
                PrintUsage();
                return 1;
            }
        }
        if (options.game_root.empty() && options.executable_path.empty()) {
            PrintUsage();
            return 1;
        }
    }

    if (gui_mode) {
        const auto workdir = options.executable_path.parent_path();
        if (via_steam) {
            // Recheck after the UI closes: the library may have moved while it was open.
            const auto steam = pal4::inject::launcher::SteamClientForGame(workdir);
            if (steam.empty()) {
                ShowGuiError(L"当前目录已无法确认为 Steam 版仙剑四。为避免打开另一份游戏，本次启动已取消。请重新打开管理器。");
                return 1;
            }
            if (auto error = pal4::inject::launcher::LaunchWithSteamTime(options.executable_path, steam)) {
                ShowGuiError(error);
                return 1;
            }
            return 0;
        }
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", options.executable_path.c_str(),
                                                   nullptr, workdir.c_str(), SW_SHOWNORMAL)) <= 32) {
            ShowGuiError(L"无法启动游戏。");
            return 1;
        }
        return 0;
    }
    if (options.executable_path.empty()) {
        options.executable_path = options.game_root / L"PAL4.exe";
    }
    if (!pal4::mods::IdentifyGame(options.executable_path)) {
        std::cerr << "Unsupported PAL4 executable. Select the verified RW 1.1 executable.\n";
        return 1;
    }
    const auto config_path = options.executable_path.parent_path() / "config.cfg";
    const auto display = LoadGameConfig(config_path);
    if (!display) {
        std::cerr << "Unrecognized or unreadable config.cfg. The existing file was preserved.\n";
        return 1;
    }
    std::wstring config_error;
    if (!SaveGameConfig(config_path, *display, &config_error)) {
        std::cerr << Utf8FromWide(config_error) << '\n';
        return 1;
    }
    pal4::inject::InjectedProcess process{};
    const auto result = pal4::inject::LaunchInjectedProcess(options, &process);
    if (!result.ok) {
        std::cerr << result.error << '\n';
        return 1;
    }

    std::cout
        << "ok pid=" << result.process_id
        << " pipe=" << result.pipe_name
        << " ready_event=" << result.ready_event_name
        << " script_mode=" << pal4::inject::ToString(result.script_mode)
        << " resumed=" << (options.resume_after_ready ? 1 : 0)
        << " background=" << (options.background_window ? 1 : 0)
        << '\n';
    process.Close();
    return 0;
}
