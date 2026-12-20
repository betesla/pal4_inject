#include "host_cli.h"
#include "bundled_mods.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "game_config.h"
#include "game_directory.h"
#include "nlohmann/json.hpp"
#include "pal4inject/dpi_override.h"
#include "pal4inject/host_display_settings.h"
#include "pal4inject/runtime_paths.h"
#include "../mods/game_profile.h"

namespace pal4::inject::launcher {
namespace {

namespace fs = std::filesystem;
using Json = nlohmann::json;

struct Handle {
    explicit Handle(HANDLE handle) : value(handle) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() {
        if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value);
    }
    HANDLE value;
};

[[noreturn]] void ThrowWin32(const char* message) {
    throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), message);
}

std::string Utf8(std::wstring_view value) {
    if (value.empty()) return {};
    const auto size = static_cast<int>(value.size());
    const auto length = WideCharToMultiByte(CP_UTF8, 0, value.data(), size, nullptr, 0, nullptr, nullptr);
    if (length <= 0) ThrowWin32("Cannot encode Windows text as UTF-8");
    std::string result(static_cast<std::size_t>(length), '\0');
    if (!WideCharToMultiByte(CP_UTF8, 0, value.data(), size, result.data(), length, nullptr, nullptr)) {
        ThrowWin32("Cannot encode Windows text as UTF-8");
    }
    return result;
}

void Print(const Json& result) {
    std::cout << result.dump(-1, ' ', false, Json::error_handler_t::replace) << '\n';
}

void Require(bool condition, const char* message) {
    if (!condition) throw std::invalid_argument(message);
}

struct Display {
    GameDisplayConfig native;
    HostDisplaySettings host;
};

Display ReadDisplay(const fs::path& game_root) {
    const auto native = LoadGameConfig(game_root / "config.cfg");
    if (!native) {
        throw std::runtime_error("Unrecognized or unreadable original config.cfg. The existing file was preserved.");
    }
    return {*native, LoadHostDisplaySettings(game_root)};
}

Json DisplayJson(const Display& display) {
    return {
        {"width", display.native.width},
        {"height", display.native.height},
        {"vsync", display.native.sync != 0},
        {"laa", display.host.large_address_aware},
        {"mode", display.host.borderless ? "borderless" : display.native.fullscreen ? "fullscreen" : "window"},
        {"monitor", display.host.monitor},
    };
}

int Resolution(const Json& value, int minimum, const char* message) {
    Require(value.is_number_integer(), message);
    if (value.is_number_unsigned()) {
        const auto number = value.get<std::uint64_t>();
        Require(number >= static_cast<std::uint64_t>(minimum) && number <= 20000, message);
        return static_cast<int>(number);
    }
    const auto number = value.get<std::int64_t>();
    Require(number >= minimum && number <= 20000, message);
    return static_cast<int>(number);
}

void MergeDisplay(Display& display, const Json& update) {
    Require(update.is_object(), "set-display requires a JSON object.");
    for (const auto& [name, value] : update.items()) {
        if (name == "width") {
            display.native.width = Resolution(value, 320, "width must be an integer from 320 to 20000.");
        } else if (name == "height") {
            display.native.height = Resolution(value, 240, "height must be an integer from 240 to 20000.");
        } else if (name == "laa") {
            Require(value.is_boolean(), "laa must be a JSON boolean.");
            display.host.large_address_aware = value.get<bool>();
        } else if (name == "vsync") {
            Require(value.is_boolean(), "vsync must be a JSON boolean.");
            display.native.sync = value.get<bool>() ? 1 : 0;
        } else if (name == "mode") {
            const auto* mode = value.get_ptr<const std::string*>();
            Require(mode && (*mode == "window" || *mode == "borderless" || *mode == "fullscreen"),
                    "mode must be window, borderless, or fullscreen.");
            display.host.borderless = *mode == "borderless";
            display.native.fullscreen = *mode == "fullscreen" ? 1 : 0;
        } else if (name == "monitor") {
            const auto* monitor = value.get_ptr<const std::string*>();
            Require(monitor && monitor->size() <= 128 &&
                    std::none_of(monitor->begin(), monitor->end(), [](unsigned char c) { return c < 0x20; }),
                    "monitor must be a UTF-8 device name from monitors, or an empty string for automatic selection.");
            display.host.monitor = *monitor;
        } else {
            throw std::invalid_argument("Unknown display setting: " + name);
        }
    }
    if (display.host.borderless) display.native.fullscreen = 0;
}

Json ReadDisplayUpdate(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Cannot read the display settings JSON file.");
    std::set<std::string> fields;
    return Json::parse(file, [&](int depth, Json::parse_event_t event, Json& item) {
        if (depth == 1 && event == Json::parse_event_t::key) {
            const auto& key = item.get_ref<const std::string&>();
            if (!fields.insert(key).second) throw std::invalid_argument("Duplicate display setting: " + key);
        }
        return true;
    });
}

void SaveDisplay(const fs::path& game, const Display& previous, const Display& desired) {
    const auto game_root = game.parent_path();
    std::wstring error;
    if (!SetGameDpiAwareness(game, desired.host.high_dpi, &error)) throw std::runtime_error(Utf8(error));
    const bool host_changed = desired.host != previous.host || previous.host.legacy_config_scale != 100;
    if (host_changed && !SaveHostDisplaySettings(game_root, desired.host, &error)) {
        throw std::runtime_error(Utf8(error));
    }
    if (SaveGameConfig(game_root / "config.cfg", desired.native, &error)) return;

    std::wstring rollback_error;
    if (host_changed && !SaveHostDisplaySettings(game_root, previous.host, &rollback_error)) {
        throw std::runtime_error(Utf8(error) + " Failed to restore host display settings: " + Utf8(rollback_error));
    }
    throw std::runtime_error(Utf8(error));
}

struct Monitor {
    std::string device;
    std::string name;
    LONG x = 0;
    LONG y = 0;
    DWORD width = 0;
    DWORD height = 0;
    bool primary = false;
};

struct MonitorEnumeration {
    std::vector<Monitor> monitors;
    std::exception_ptr error;
};

BOOL CALLBACK ReadMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM context) {
    auto& enumeration = *reinterpret_cast<MonitorEnumeration*>(context);
    try {
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(monitor, &info)) return TRUE;

        DISPLAY_DEVICEW device{};
        device.cb = sizeof(device);
        const bool named = EnumDisplayDevicesW(info.szDevice, 0, &device, 0) != FALSE;
        Monitor entry{
            Utf8(info.szDevice), Utf8(named ? device.DeviceString : info.szDevice),
            info.rcMonitor.left, info.rcMonitor.top, 0, 0, (info.dwFlags & MONITORINFOF_PRIMARY) != 0};
        DEVMODEW desktop{};
        desktop.dmSize = sizeof(desktop);
        if (EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &desktop)) {
            entry.width = desktop.dmPelsWidth;
            entry.height = desktop.dmPelsHeight;
        }
        enumeration.monitors.push_back(std::move(entry));
        return TRUE;
    } catch (...) {
        enumeration.error = std::current_exception();
        return FALSE;
    }
}

Json ReadMonitors() {
    MonitorEnumeration enumeration;
    const bool success = EnumDisplayMonitors(nullptr, nullptr, &ReadMonitor,
        reinterpret_cast<LPARAM>(&enumeration)) != FALSE;
    if (enumeration.error) std::rethrow_exception(enumeration.error);
    if (!success) ThrowWin32("Cannot enumerate monitors");
    auto& monitors = enumeration.monitors;
    std::stable_sort(monitors.begin(), monitors.end(), [](const Monitor& left, const Monitor& right) {
        if (left.primary != right.primary) return left.primary;
        return left.x != right.x ? left.x < right.x : left.y < right.y;
    });
    Json result = Json::array();
    for (const auto& monitor : monitors) {
        result.push_back({{"device", monitor.device}, {"name", monitor.name}, {"primary", monitor.primary},
            {"x", monitor.x}, {"y", monitor.y}, {"desktop_width", monitor.width}, {"desktop_height", monitor.height}});
    }
    return result;
}

void Install(const fs::path& game, const fs::path& manager_root) {
    std::string error;
    if (!mods::InstallProxy(game, manager_root, error)) throw std::runtime_error(error);
}

Json StartGame(const fs::path& game, const fs::path& manager_root, bool wait) {
    const auto game_root = game.parent_path();
    const auto display = ReadDisplay(game_root);
    auto native = display.native;
    if (display.host.borderless) native.fullscreen = 0;
    std::wstring error;
    if (!SaveGameConfig(game_root / "config.cfg", native, &error)) {
        throw std::runtime_error(Utf8(error));
    }
    Install(game, manager_root);

    const auto executable = mods::LaunchExecutable(game, display.host.large_address_aware);
    if (!SetGameDpiAwareness(executable, display.host.high_dpi, &error)) throw std::runtime_error(Utf8(error));
    std::wstring command = L"\"" + executable.native() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, 0,
                        nullptr, game_root.c_str(), &startup, &info)) {
        ThrowWin32("Cannot start the original PAL4 executable");
    }
    const Handle process(info.hProcess);
    const Handle thread(info.hThread);
    Json result{{"pid", info.dwProcessId}};
    if (wait) {
        if (WaitForSingleObject(process.value, INFINITE) != WAIT_OBJECT_0) {
            ThrowWin32("Cannot wait for PAL4 to exit");
        }
        DWORD exit_code = 0;
        if (!GetExitCodeProcess(process.value, &exit_code)) ThrowWin32("Cannot read PAL4 exit code");
        result["exit_code"] = exit_code;
    }
    return result;
}

std::string_view LogField(std::string_view line, std::string_view prefix) {
    while (!line.empty()) {
        const auto split = line.find(' ');
        const auto word = line.substr(0, split);
        if (word.starts_with(prefix)) return word.substr(prefix.size());
        if (split == line.npos) break;
        line.remove_prefix(split + 1);
    }
    return {};
}

Json ReadBootStatus(const fs::path& data_dir) {
    Json report{{"status", "no_log"}, {"safe_mode_next_launch", fs::exists(data_dir / "disable-mods")},
        {"loaded_mods", Json::object()}, {"warnings", Json::array()}};
    const auto path = data_dir / "mod_host.log";
    std::ifstream log(path, std::ios::binary | std::ios::ate);
    if (!log) {
        if (fs::exists(path)) throw std::runtime_error("Cannot read mod_host.log.");
        return report;
    }
    const auto size = static_cast<std::streamoff>(log.tellg());
    if (size < 0) throw std::runtime_error("Cannot determine the size of mod_host.log.");
    constexpr std::streamoff kTailBytes = 64 * 1024;
    const auto bytes = (std::min)(kTailBytes, size);
    log.seekg(-bytes, std::ios::end);
    std::string tail(static_cast<std::size_t>(bytes), '\0');
    log.read(tail.data(), bytes);
    tail.resize(static_cast<std::size_t>(log.gcount()));
    report["status"] = "incomplete";
    std::istringstream events(std::move(tail));
    bool session_started = false;
    bool store_error = false;
    for (std::string entry; std::getline(events, entry);) {
        if (!entry.empty() && entry.back() == '\r') entry.pop_back();
        if (entry.starts_with("mod_store_error ")) {
            store_error = true;
            continue;
        }
        if (entry.starts_with("mod_host_start ") || entry.starts_with("mod_host_passthrough ")) {
            session_started = entry.starts_with("mod_host_start ");
            report["status"] = session_started ? "loaded" : "passthrough";
            report["build"] = LogField(entry, "build=");
            report["pid"] = nullptr;
            if (const auto value = LogField(entry, "pid="); !value.empty()) {
                std::uint32_t pid = 0;
                const auto* last = value.data() + value.size();
                const auto parsed = std::from_chars(value.data(), last, pid);
                if (parsed.ec == std::errc{} && parsed.ptr == last) report["pid"] = pid;
            }
            report["safe_mode"] = LogField(entry, "safe=") == "1";
            report["loaded_mods"] = Json::object();
            report["warnings"] = Json::array();
            if (session_started && store_error) report["warnings"].push_back({{"event", "mod_store_error"}});
            store_error = false;
            continue;
        }
        if (!session_started) continue;
        if (entry == "mod_phase=ready" || entry == "mod_phase=hook_registration_failed" ||
            entry == "mod_phase=bootstrap_failed") {
            report["status"] = std::string_view(entry).substr(std::string_view("mod_phase=").size());
        } else if (entry.starts_with("mod_loaded ")) {
            const std::string id(LogField(entry, "id="));
            if (!id.empty()) report["loaded_mods"][id] = LogField(entry, "version=");
        } else if (entry.starts_with("mod_load_failed ") || entry.starts_with("mod_registration_failed ") ||
                   entry.starts_with("mod_conflict ") || entry.starts_with("mod_claim_undeclared ") ||
                   entry.starts_with("mod_callback_failed ")) {
            report["warnings"].push_back({{"event", entry.substr(0, entry.find(' '))},
                {"id", LogField(entry, "id=")}, {"version", LogField(entry, "version=")},
                {"win32", LogField(entry, "win32=")}});
        }
    }
    return report;
}

void SetSafeMode(const fs::path& data_dir, bool enabled) {
    const auto marker = data_dir / "disable-mods";
    if (enabled) {
        fs::create_directories(data_dir);
        const Handle file(CreateFileW(marker.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
            nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (file.value == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS) {
            ThrowWin32("Cannot enable safe mode");
        }
    } else if (!DeleteFileW(marker.c_str())) {
        const auto code = GetLastError();
        if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND) ThrowWin32("Cannot disable safe mode");
    }
}

}  // namespace

bool RunHostCommand(const fs::path& executable, const fs::path& manager_root,
                    std::span<const std::wstring_view> args) {
    if (args.empty()) return false;
    const auto command = args.front();
    if (command == L"monitors") {
        Require(args.size() == 1, "Usage: monitors");
        Print(ReadMonitors());
        return true;
    }
    if (command != L"display" && command != L"set-display" && command != L"install-proxy" &&
        command != L"launch" && command != L"boot-status" && command != L"safe-mode" && command != L"provision" &&
        command != L"tidy-directory" && command != L"restore-directory" && command != L"directory-status") {
        return false;
    }
    const auto game = fs::absolute(executable).lexically_normal();
    if (command == L"install-proxy") {
        Require(args.size() == 1, "Usage: install-proxy");
        Install(game, manager_root);
        Print({{"installed", true}});
        return true;
    }
    if (command == L"provision") {
        Require(args.size() == 1, "Usage: provision");
        std::string error;
        if (!mods::PrepareGameExecutable(game, manager_root, error)) throw std::runtime_error(error);
        Print({{"provisioned", ProvisionBundledMods(game, manager_root)}});
        return true;
    }
    if (!mods::IdentifyGame(game)) {
        throw std::runtime_error("Unsupported PAL4 executable. Select the verified RW 1.1 executable.");
    }
    const auto game_root = game.parent_path();
    const auto data = PackagedPayloadDirectory(game_root);
    if (command == L"display") {
        Require(args.size() == 1, "Usage: display");
        Print(DisplayJson(ReadDisplay(game_root)));
    } else if (command == L"set-display") {
        Require(args.size() == 2, "Usage: set-display <json-file>");
        const auto previous = ReadDisplay(game_root);
        auto desired = previous;
        MergeDisplay(desired, ReadDisplayUpdate(fs::path(args[1])));
        SaveDisplay(game, previous, desired);
        Print(DisplayJson(desired));
    } else if (command == L"launch") {
        Require(args.size() == 1 || (args.size() == 2 && args[1] == L"--wait"), "Usage: launch [--wait]");
        ProvisionBundledMods(game, manager_root);
        const auto result = StartGame(game, manager_root, args.size() == 2);
        Print(result);
        const auto exit_code = result.value("exit_code", DWORD{0});
        if (exit_code != 0) throw std::runtime_error("PAL4 exited with code " + std::to_string(exit_code) + ".");
    } else if (command == L"boot-status") {
        Require(args.size() == 1, "Usage: boot-status");
        Print(ReadBootStatus(data));
    } else if (command == L"tidy-directory") {
        Require(args.size() == 1, "Usage: tidy-directory");
        const auto archived = TidyGameDirectory(game);
        Print({{"archived", archived}, {"can_restore", HasGameDirectoryBackup(game)}});
    } else if (command == L"restore-directory") {
        Require(args.size() == 1, "Usage: restore-directory");
        Print({{"restored", RestoreGameDirectory(game)}});
    } else if (command == L"directory-status") {
        Require(args.size() == 1, "Usage: directory-status");
        Print({{"can_restore", HasGameDirectoryBackup(game)},
               {"config", Utf8((game_root / "config.cfg").wstring())},
               {"archive", Utf8((data / "rootelse").wstring())}});
    } else {
        Require(args.size() == 2 && (args[1] == L"on" || args[1] == L"off"), "Usage: safe-mode on|off");
        const bool enabled = args[1] == L"on";
        SetSafeMode(data, enabled);
        Print({{"safe_mode_next_launch", enabled}});
    }
    return true;
}

}  // namespace pal4::inject::launcher
