#include "game_config.h"
#include "pal4inject/display_scaling.h"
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
    Check(LoadHostDisplaySettings(directory.path) == HostDisplaySettings{}, "missing host display settings");
    const HostDisplaySettings borderless{true, R"(\\.\DISPLAY2)"};
    Check(SaveHostDisplaySettings(directory.path, borderless, &error), "save borderless mode");
    Check(LoadHostDisplaySettings(directory.path) == borderless, "load selected display");
    const auto ini = directory.path / "mods/display.ini";
    std::ofstream(ini) << "[display]\nborderless=1\nmonitor=" << borderless.monitor << "\n";
    Check(LoadHostDisplaySettings(directory.path) == borderless, "legacy config must default to LAA off");
    std::ofstream(ini, std::ios::app) << "laa=invalid\n";
    Check(LoadHostDisplaySettings(directory.path) == borderless, "malformed LAA option must stay off");
    const HostDisplaySettings plain{false, borderless.monitor, true};
    Check(SaveHostDisplaySettings(directory.path, plain, &error), "switch to a native display mode");
    Check(LoadHostDisplaySettings(directory.path) == plain, "retain selected display for borderless mode");
    Check(!SaveHostDisplaySettings(directory.path, {true, "bad\nmonitor"}, &error),
          "invalid monitor identifier was accepted");
    Check(LoadHostDisplaySettings(directory.path) == plain, "failed save disturbed the previous display choice");

    const HostDisplaySettings scaled{true, borderless.monitor, false, 150, 150};
    Check(SaveHostDisplaySettings(directory.path, scaled, &error), "save window scale settings");
    Check(LoadHostDisplaySettings(directory.path) == scaled, "load window scale settings");
    std::ofstream(ini) << "[display]\nborderless=1\nmonitor=" << borderless.monitor
                       << "\nlaa=0\nscale=abc\nconfig_scale=1\n";
    Check(LoadHostDisplaySettings(directory.path) == borderless,
          "malformed scale options must fall back to defaults");
    Check(!SaveHostDisplaySettings(directory.path, {true, borderless.monitor, false, 40, 100}, &error),
          "invalid window scale was accepted");
    Check(!SaveHostDisplaySettings(directory.path, {true, borderless.monitor, false, 120, 600}, &error),
          "invalid config scale was accepted");

    using namespace pal4::inject;
    Check(QuerySystemDpi() > 0, "system dpi query failed");
    Check(ScalePercentFromDpi(96) == 100, "96 dpi should be 100%");
    Check(ScalePercentFromDpi(120) == 125, "120 dpi should be 125%");
    Check(ScalePercentFromDpi(144) == 150, "144 dpi should be 150%");
    Check(ScalePercentFromDpi(192) == 200, "192 dpi should be 200%");
    Check(ScalePercentFromDpi(0) == 100, "invalid dpi should fall back to 100%");
    Check(PhysicalToLogicalPixels(2560, 150) == 1707, "2560 at 150% should write 1707");
    Check(PhysicalToLogicalPixels(1920, 150) == 1280, "1920 at 150% should write 1280");
    Check(PhysicalToLogicalPixels(1920, 125) == 1536, "1920 at 125% should write 1536");
    Check(PhysicalToLogicalPixels(1920, 100) == 1920, "100% should keep the resolution");
    Check(LogicalToPhysicalPixels(1280, 150) == 1920, "1280 at 150% should restore 1920");
    Check(EffectiveScalePercent(0, 150) == 150, "auto should follow the Windows scale");
    Check(EffectiveScalePercent(100, 150) == 100, "manual scale should override Windows");
    Check(EffectiveScalePercent(0, 0) == 100, "missing Windows scale should fall back to 100%");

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

}  // namespace

int main() {
    try {
        Run();
        std::cout << "game config tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
