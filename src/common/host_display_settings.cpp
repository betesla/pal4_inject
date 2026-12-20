#include "pal4inject/host_display_settings.h"
#include "pal4inject/runtime_paths.h"

#include <charconv>
#include <fstream>
#include <string_view>
#include <utility>
#include <windows.h>

namespace pal4::inject {
namespace {

constexpr int kMinimumScalePercent = 50;
constexpr int kMaximumScalePercent = 500;

bool ValidMonitor(std::string_view name) {
    return name.size() <= 128 && name.find_first_of("\r\n") == name.npos &&
        name.find('\0') == name.npos;
}

bool ValidConfiguredScale(const int percent) {
    return percent == 0 ||
        (percent >= kMinimumScalePercent && percent <= kMaximumScalePercent);
}

bool ValidAppliedScale(const int percent) {
    return percent >= kMinimumScalePercent && percent <= kMaximumScalePercent;
}

bool ParseInteger(const std::string_view text, int* value) {
    if (text.empty()) return false;
    int parsed = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size()) return false;
    *value = parsed;
    return true;
}

}  // namespace

HostDisplaySettings LoadHostDisplaySettings(const std::filesystem::path& game_root) {
    std::ifstream file(PackagedPayloadDirectory(game_root) / L"display.ini");
    std::string section, mode, monitor;
    if (!std::getline(file, section) || section != "[display]" ||
        !std::getline(file, mode) || (mode != "borderless=0" && mode != "borderless=1") ||
        !std::getline(file, monitor) || !monitor.starts_with("monitor=")) {
        return {};
    }
    auto name = monitor.substr(std::string_view("monitor=").size());
    if (!ValidMonitor(name)) return {};
    HostDisplaySettings settings;
    settings.borderless = mode == "borderless=1";
    settings.monitor = std::move(name);
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.starts_with("laa=")) {
            settings.large_address_aware = line == "laa=1";
        } else if (line.starts_with("scale=")) {
            int value = 0;
            if (ParseInteger(std::string_view(line).substr(6), &value) && ValidConfiguredScale(value)) {
                settings.window_scale = value;
            }
        } else if (line.starts_with("config_scale=")) {
            int value = 0;
            if (ParseInteger(std::string_view(line).substr(13), &value) && ValidAppliedScale(value)) {
                settings.config_scale = value;
            }
        }
    }
    return settings;
}

bool SaveHostDisplaySettings(const std::filesystem::path& game_root,
    const HostDisplaySettings& settings, std::wstring* error) {
    if (error) error->clear();
    if (!ValidMonitor(settings.monitor)) {
        if (error) *error = L"显示器标识无效。";
        return false;
    }
    if (!ValidConfiguredScale(settings.window_scale) || !ValidAppliedScale(settings.config_scale)) {
        if (error) *error = L"显示缩放比例无效。";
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
             << "\nmonitor=" << settings.monitor << "\nlaa=" << (settings.large_address_aware ? '1' : '0')
             << "\nscale=" << settings.window_scale
             << "\nconfig_scale=" << settings.config_scale << '\n';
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
