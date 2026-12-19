#include "pal4inject/host_display_settings.h"
#include "pal4inject/runtime_paths.h"

#include <fstream>
#include <string_view>
#include <utility>
#include <windows.h>

namespace pal4::inject {
namespace {

bool ValidMonitor(std::string_view name) {
    return name.size() <= 128 && name.find_first_of("\r\n") == name.npos &&
        name.find('\0') == name.npos;
}

}  // namespace

HostDisplaySettings LoadHostDisplaySettings(const std::filesystem::path& game_root) {
    // The launcher is Win32. Only default to LAA on a 64-bit OS, and only
    // when the setting is absent (fresh install or pre-0.3.15 display.ini).
    BOOL wow64 = FALSE;
    const bool default_laa = IsWow64Process(GetCurrentProcess(), &wow64) && wow64;
    const auto path = PackagedPayloadDirectory(game_root) / L"display.ini";
    std::ifstream file(path);
    if (!file) {
        std::error_code error;
        return {false, {}, default_laa && !std::filesystem::exists(path, error) && !error};
    }
    std::string section, mode, monitor;
    if (!std::getline(file, section) || section != "[display]" ||
        !std::getline(file, mode) || (mode != "borderless=0" && mode != "borderless=1") ||
        !std::getline(file, monitor) || !monitor.starts_with("monitor=")) {
        return {};
    }
    auto name = monitor.substr(std::string_view("monitor=").size());
    if (!ValidMonitor(name)) return {};
    std::string laa;
    const bool enabled = std::getline(file, laa) ? laa == "laa=1" : file.eof() && default_laa;
    return {mode == "borderless=1", std::move(name), enabled};
}

bool SaveHostDisplaySettings(const std::filesystem::path& game_root,
    const HostDisplaySettings& settings, std::wstring* error) {
    if (error) error->clear();
    if (!ValidMonitor(settings.monitor)) {
        if (error) *error = L"显示器标识无效。";
        return false;
    }
    const auto directory = PackagedPayloadDirectory(game_root);
    std::error_code io_error;
    std::filesystem::create_directories(directory, io_error);
    const auto target = directory / L"display.ini";
    auto temporary = target;
    temporary += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    if (!io_error) {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << "[display]\nborderless=" << (settings.borderless ? '1' : '0')
             << "\nmonitor=" << settings.monitor << "\nlaa=" << (settings.large_address_aware ? '1' : '0') << '\n';
        file.close();
        if (file && MoveFileExW(temporary.c_str(), target.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return true;
        }
        std::filesystem::remove(temporary, io_error);
    }
    if (error) *error = L"无法保存宿主显示设置。";
    return false;
}

}  // namespace pal4::inject
