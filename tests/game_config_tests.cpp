#include "game_config.h"
#include "hd_resolution.h"
#include "pal4inject/display_scaling.h"
#include "pal4inject/dpi_override.h"
#include "pal4inject/host_display_settings.h"

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;
using namespace pal4::inject::launcher;

namespace {

using Bytes = std::vector<std::uint8_t>;

void Check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void PutWord(Bytes& bytes, std::uint32_t word) {
    for (unsigned shift = 0; shift < 32; shift += 8) {
        bytes.push_back(static_cast<std::uint8_t>(word >> shift));
    }
}

void PutText(Bytes& bytes, std::string_view text) {
    bytes.insert(bytes.end(), text.begin(), text.end());
}

void PutString(Bytes& bytes, std::string_view text) {
    PutWord(bytes, static_cast<std::uint32_t>(text.size()));
    PutText(bytes, text);
}

void PutInt(Bytes& bytes, std::string_view key, int value) {
    PutWord(bytes, 1);
    PutString(bytes, key);
    PutWord(bytes, static_cast<std::uint32_t>(value));
}

Bytes Legacy(std::size_t prefix, const GameDisplayConfig& display) {
    Bytes bytes(prefix, 0);
    PutText(bytes, "fullscreen");
    PutWord(bytes, display.fullscreen);
    PutText(bytes, "height");
    PutWord(bytes, display.height);
    PutText(bytes, "sync");
    PutWord(bytes, display.sync);
    PutText(bytes, "widescreen");
    PutWord(bytes, display.widescreen);
    PutText(bytes, "width");
    PutWord(bytes, display.width);
    return bytes;
}

Bytes Native(const GameDisplayConfig& display, bool extra = false) {
    Bytes bytes;
    PutWord(bytes, 1);
    PutWord(bytes, 1);
    PutString(bytes, "");
    PutWord(bytes, extra ? 10 : 5);
    if (extra) {
        PutWord(bytes, 3);
        PutString(bytes, "comment");
        PutString(bytes, "width followed by opaque data");
    }
    PutInt(bytes, "fullscreen", display.fullscreen);
    PutInt(bytes, "height", display.height);
    PutInt(bytes, "sync", display.sync);
    if (extra) {
        PutWord(bytes, 2);
        PutString(bytes, "otherfloat");
        PutWord(bytes, 0x40000000);
        PutWord(bytes, 0);
        PutString(bytes, "otherbyte");
        bytes.push_back(39);
        PutWord(bytes, 4);
        PutString(bytes, "otherblob");
        PutWord(bytes, 4);
        PutWord(bytes, 0x44332211);
    }
    PutInt(bytes, "widescreen", display.widescreen);
    PutInt(bytes, "width", display.width);
    if (extra) PutInt(bytes, "width", 111);
    PutWord(bytes, extra ? 1 : 0);
    if (extra) {
        PutString(bytes, "child");
        PutWord(bytes, 1);
        PutInt(bytes, "width", 111);
        PutWord(bytes, 0);
    }
    return bytes;
}

void Write(const fs::path& path, const Bytes& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    Check(static_cast<bool>(file), "cannot write test fixture");
}

Bytes Read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    Check(static_cast<bool>(file), "cannot read test fixture");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

struct TempDirectory {
    fs::path path = fs::temp_directory_path() /
        (L"PAL4-config-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
            std::to_wstring(GetTickCount64()));

    TempDirectory() { Check(fs::create_directory(path), "cannot create config test directory"); }
    ~TempDirectory() {
        std::error_code ignored;
        fs::remove(path / "mods/display.ini", ignored);
        for (const auto& entry : fs::directory_iterator(path, ignored)) fs::remove(entry.path(), ignored);
        fs::remove(path, ignored);
    }
};

void Run() {
    const TempDirectory directory;
    const auto path = directory.path / "config.cfg";
    const auto backup = directory.path / "config.cfg.bak";
    const GameDisplayConfig saved{0, 1, 1920, 1080, 0};
    std::wstring error;
    using namespace pal4::inject;
    Check(LoadHostDisplaySettings(directory.path) == HostDisplaySettings{}, "missing settings must keep high DPI off");
    const HostDisplaySettings borderless{true, R"(\\.\DISPLAY2)"};
    Check(SaveHostDisplaySettings(directory.path, borderless, &error), "save borderless mode");
    Check(LoadHostDisplaySettings(directory.path) == borderless, "load selected display");
    const auto ini = directory.path / "mods/display.ini";
    std::ofstream(ini) << "[display]\nborderless=1\nmonitor=" << borderless.monitor << "\n";
    Check(LoadHostDisplaySettings(directory.path) == borderless, "legacy config must default LAA and high DPI off");
    std::ofstream(ini, std::ios::app) << "laa=invalid\n";
    Check(LoadHostDisplaySettings(directory.path) == borderless, "malformed LAA option must stay off");
    std::ofstream(ini, std::ios::app) << "steam=invalid\n";
    Check(!LoadHostDisplaySettings(directory.path).launch_via_steam, "invalid Steam flag must stay off");
    auto steam = borderless;
    steam.launch_via_steam = true;
    Check(SaveHostDisplaySettings(directory.path, steam, &error) &&
          LoadHostDisplaySettings(directory.path) == steam, "Steam launch preference must persist");
    const HostDisplaySettings plain{false, borderless.monitor, true};
    Check(SaveHostDisplaySettings(directory.path, plain, &error), "switch to a native display mode");
    Check(LoadHostDisplaySettings(directory.path) == plain, "retain selected display for borderless mode");
    Check(!SaveHostDisplaySettings(directory.path, {true, "bad\nmonitor"}, &error),
          "invalid monitor identifier was accepted");
    Check(LoadHostDisplaySettings(directory.path) == plain, "failed save disturbed the previous display choice");

    const HostDisplaySettings no_high_dpi{false, borderless.monitor, true, false};
    Check(SaveHostDisplaySettings(directory.path, no_high_dpi, &error), "save with high DPI disabled");
    Check(LoadHostDisplaySettings(directory.path) == no_high_dpi, "disabled high DPI must survive save/load");
    const HostDisplaySettings with_high_dpi{false, borderless.monitor, true, true};
    Check(SaveHostDisplaySettings(directory.path, with_high_dpi, &error), "save with high DPI enabled");
    Check(LoadHostDisplaySettings(directory.path) == with_high_dpi, "explicit high DPI choice must survive save/load");

    std::ofstream(ini) << "[display]\nborderless=1\nmonitor=" << borderless.monitor
                       << "\nlaa=0\nscale=0\nconfig_scale=150\n";
    const HostDisplaySettings legacy_settings{true, borderless.monitor, false, false, 150};
    Check(LoadHostDisplaySettings(directory.path) == legacy_settings,
          "legacy config scale was not read for migration");
    Check(SaveHostDisplaySettings(directory.path, legacy_settings, &error), "save without legacy scale");
    const HostDisplaySettings migrated_legacy{true, borderless.monitor, false, false};
    Check(LoadHostDisplaySettings(directory.path) == migrated_legacy, "saved display file kept legacy scale fields");
    std::ofstream(ini) << "[display]\nborderless=1\nmonitor=" << borderless.monitor
                       << "\nlaa=0\ndpi_aware=0\nscale=abc\nconfig_scale=1\n";
    const HostDisplaySettings explicit_no_dpi{true, borderless.monitor, false, false};
    Check(LoadHostDisplaySettings(directory.path) == explicit_no_dpi,
          "explicit high DPI option must survive malformed legacy fields");

    using namespace pal4::inject;
    Check(QuerySystemDpi() > 0, "system dpi query failed");
    Check(ScalePercentFromDpi(96) == 100, "96 dpi should be 100%");
    Check(ScalePercentFromDpi(120) == 125, "120 dpi should be 125%");
    Check(ScalePercentFromDpi(144) == 150, "144 dpi should be 150%");
    Check(ScalePercentFromDpi(192) == 200, "192 dpi should be 200%");
    Check(ScalePercentFromDpi(0) == 100, "invalid dpi should fall back to 100%");
    Check(LogicalToPhysicalPixels(1280, 150) == 1920, "1280 at 150% should restore 1920");
    Check(LogicalToPhysicalPixels(1707, 150) == 2561, "1707 at 150% should round to 2561 before snapping");
    Check(LogicalToPhysicalPixels(1920, 100) == 1920, "100% should keep the resolution");

    Check(UpdateDpiAwarenessLayer(L"", true) == L"~ HIGHDPIAWARE", "enable DPI layer on empty value");
    Check(UpdateDpiAwarenessLayer(L"~ WIN7RTM", true) == L"~ WIN7RTM HIGHDPIAWARE",
          "enable DPI layer must preserve other compatibility flags");
    Check(UpdateDpiAwarenessLayer(L"~ HIGHDPIAWARE", true) == L"~ HIGHDPIAWARE",
          "existing DPI layer must stay unchanged");
    Check(UpdateDpiAwarenessLayer(L"~ highdpiaware", true) == L"~ highdpiaware",
          "DPI layer comparison must be case-insensitive");
    Check(UpdateDpiAwarenessLayer(L"~ HIGHDPIAWARE", false).empty(),
          "disabling DPI layer should clear the compatibility value");
    Check(UpdateDpiAwarenessLayer(L"~ WIN7RTM HIGHDPIAWARE", false) == L"~ WIN7RTM",
          "disabling DPI layer must preserve other compatibility flags");
    Check(UpdateDpiAwarenessLayer(L"~ RUNASADMIN", false) == L"~ RUNASADMIN",
          "disabling missing DPI layer must not change unrelated flags");
    {
        const auto probe = fs::temp_directory_path() / L"PAL4-dpi-layer-probe" / L"PAL4.exe";
        const auto layer_path = fs::absolute(probe).lexically_normal().wstring();
        std::wstring dpi_error;
        Check(SetExecutableDpiAwareness(probe, true, &dpi_error), "write game DPI compatibility layer");
        wchar_t value[256]{};
        DWORD bytes = sizeof(value);
        HKEY key = nullptr;
        Check(RegOpenKeyExW(HKEY_CURRENT_USER,
                  L"Software\\Microsoft\\Windows NT\\CurrentVersion\\AppCompatFlags\\Layers",
                  0, KEY_READ, &key) == ERROR_SUCCESS, "open AppCompatFlags layers");
        const auto read_status = RegQueryValueExW(key, layer_path.c_str(), nullptr, nullptr,
            reinterpret_cast<LPBYTE>(value), &bytes);
        RegCloseKey(key);
        Check(read_status == ERROR_SUCCESS && std::wstring(value).find(L"HIGHDPIAWARE") != std::wstring::npos,
              "game DPI compatibility layer was not saved");
        Check(SetExecutableDpiAwareness(probe, false, &dpi_error), "remove game DPI compatibility layer");
        Check(RegOpenKeyExW(HKEY_CURRENT_USER,
                  L"Software\\Microsoft\\Windows NT\\CurrentVersion\\AppCompatFlags\\Layers",
                  0, KEY_READ, &key) == ERROR_SUCCESS, "reopen AppCompatFlags layers");
        const auto after = RegQueryValueExW(key, layer_path.c_str(), nullptr, nullptr, nullptr, nullptr);
        RegCloseKey(key);
        Check(after == ERROR_FILE_NOT_FOUND, "game DPI compatibility layer was not cleaned up");
    }

    Check(LoadGameConfig(path) == GameDisplayConfig{}, "missing file should have native defaults");
    Check(SaveGameConfig(path, saved, &error), "create missing config");
    Check(Read(path) == Native(saved) && !fs::exists(backup), "new file must use native binary XML");
    Check(Read(path).size() == 115, "new file length should match verified sample");

    for (const auto prefix : {20, 24}) {
        const auto legacy = Legacy(prefix, saved);
        Write(path, legacy);
        Check(LoadGameConfig(path) == saved, "legacy settings should load intact");
        Check(SaveGameConfig(path, saved, &error), "migrate legacy file even with unchanged settings");
        Check(Read(path) == Native(saved) && Read(backup) == legacy, "migration must preserve values and backup bytes");
        const auto stamp = fs::last_write_time(path);
        Check(SaveGameConfig(path, saved, &error), "second load should keep native config");
        Check(fs::last_write_time(path) == stamp && Read(backup) == legacy, "unchanged native file or backup was rewritten");
    }

    auto edited = saved;
    edited.width = 1600;
    Write(path, Native(saved, true));
    Check(LoadGameConfig(path) == saved, "native config with nested nodes");
    Check(SaveGameConfig(path, edited, &error), "edit native config with unknown attributes and children");
    Check(Read(path) == Native(edited, true) && Read(backup) == Native(saved, true),
        "native edit should change only the requested root field");

    auto invalid_legacy = Legacy(24, saved);
    invalid_legacy[13] = 0xFF;
    auto truncated = Native(saved);
    truncated.pop_back();
    for (const auto& invalid : {Bytes{}, invalid_legacy, truncated}) {
        const auto original_backup = Read(backup);
        Write(path, invalid);
        Check(!LoadGameConfig(path), "unrecognized config must not be parsed");
        Check(!SaveGameConfig(path, saved, &error) && !error.empty(), "unrecognized config save must fail");
        Check(Read(path) == invalid && Read(backup) == original_backup, "unrecognized config was modified");
    }

    fs::remove(backup);
    fs::create_directory(backup);
    Write(path, Native(saved));
    Check(!SaveGameConfig(path, edited, &error), "save should fail if prior settings cannot be backed up");
    Check(Read(path) == Native(saved), "failed save must preserve the original");

}

void TestHdResolution() {
    LauncherUiState state;
    auto& display = state.display;
    display.width = 1024;
    display.height = 768;
    constexpr auto hd = "aither.widescreen_hd_redrawn";
    Check(NeedsHdResolutionPrompt(hd, display), "HD needs a prompt at 4:3");
    Check(NeedsHdResolutionPrompt("aither.widescreen_hd_frame_test", display), "HD frame test missing");
    Check(NeedsHdResolutionPrompt("aither.widescreen_hd_2k", display), "HD 2K missing");
    Check(!NeedsHdResolutionPrompt("aither.widescreen", display) &&
          !NeedsHdResolutionPrompt("aither.widescreen_hd_other", display) &&
          !NeedsHdResolutionPrompt("", display), "non-HD operations should never prompt");
    const auto original = display;
    MonitorDisplayInfo secondary;
    secondary.device_name = "secondary";
    secondary.desktop_width = 1920;
    state.monitors.push_back(secondary);
    Check(!SetPrimaryHdResolution(state) && display == original, "no primary should preserve dimensions");

    MonitorDisplayInfo primary;
    primary.primary = true;
    primary.device_name = "primary";
    primary.desktop_width = 2560;
    primary.desktop_height = 1600;
    primary.scale_percent = 150;
    primary.resolutions.push_back({2560, 1440});
    state.monitors.push_back(primary);
    state.show_custom_resolution = true;
    Check(SetPrimaryHdResolution(state) && display.width == 2560 && display.height == 1440 &&
          !state.show_custom_resolution && !NeedsHdResolutionPrompt(hd, display),
          "use primary physical width and a listed 16:9 mode");
    state.host_display.borderless = true;
    state.host_display.monitor = secondary.device_name;
    state.monitors.back().desktop_width = 1366;
    Check(SetPrimaryHdResolution(state) && display.width == 1366 && display.height == 768 &&
          state.show_custom_resolution && !NeedsHdResolutionPrompt(hd, display),
          "rounded 1366x768 should work even on a secondary output");
    Check(state.host_display.borderless && state.host_display.monitor == secondary.device_name,
          "the output monitor and mode must not change");
    display.width = 1920;
    display.height = 1081;
    Check(NeedsHdResolutionPrompt(hd, display), "honor the HD mod's aspect tolerance");
    display.height = 1080;
    Check(!NeedsHdResolutionPrompt(hd, display), "no prompt at 16:9");
}

}  // namespace

int main() {
    try {
        TestHdResolution();
        Run();
        std::cout << "game config tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
