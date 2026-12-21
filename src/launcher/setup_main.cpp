#include "setup_engine.h"
#include "setup_ui.h"
#include "game_detection.h"
#include "update_installer.h"
#include "nlohmann/json.hpp"

#include <shellapi.h>
#include <stdexcept>
#include <vector>

namespace pal4::inject::launcher {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;

void Print(const std::string& message, DWORD stream = STD_OUTPUT_HANDLE) {
    const auto output = GetStdHandle(stream);
    const auto line = message + "\r\n";
    DWORD written;
    if (GetConsoleMode(output, &written)) {
        const auto wide = update::Wide(line);
        WriteConsoleW(output, wide.c_str(), static_cast<DWORD>(wide.size()), &written, nullptr);
    } else {
        WriteFile(output, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    }
}

std::string_view Status(CpkStatus status) {
    switch (status) {
    case CpkStatus::original: return "original";
    case CpkStatus::modified: return "modified";
    case CpkStatus::missing: return "missing";
    case CpkStatus::extra: return "extra";
    default: return "unreadable";
    }
}

int Check(const fs::path& selected) {
    if (!fs::is_directory(selected)) throw std::runtime_error("请选择游戏根目录。");
    const auto directory = fs::canonical(selected);
    const auto platform = InstalledPlatform(directory);
    const auto rows = CheckGameCpks(directory);
    Json result{{"platform", platform == GamePlatform::manual ? "未知" : PlatformName(platform)},
                {"edition", GameEdition(platform, rows)}, {"directory", update::Utf8(directory.native())},
                {"cpks", Json::array()}};
    bool valid = true;
    for (const auto& row : rows) {
        if (row.status != CpkStatus::original && row.status != CpkStatus::extra) valid = false;
        result["cpks"].push_back({{"name", row.name}, {"status", Status(row.status)},
            {"expected_sha256", row.expected_sha256}, {"actual_sha256", row.actual_sha256}});
    }
    Print(result.dump());
    return valid ? 0 : 1;
}

// Do not run the removal transaction from the executable it must restore or
// delete. Cache one verified worker per build outside the game directory.
int StartRemoval(const fs::path& self, bool silent) {
    const auto temp = fs::temp_directory_path();
    const auto hash = update::Sha256(self);
    const auto worker = temp / ("PAL4Mods-Uninstall-" + hash + ".exe");
    if (!CopyFileW(self.c_str(), worker.c_str(), TRUE) && GetLastError() != ERROR_FILE_EXISTS)
        throw std::runtime_error("无法在临时目录准备卸载程序。");
    if (fs::symlink_status(worker).type() != fs::file_type::regular)
        throw std::runtime_error("卸载临时文件类型异常。");
    update::VerifyFile(worker, fs::file_size(self), hash);
    auto command = update::QuoteArgument(worker.native()) + (silent ? L" --remove-silent " : L" --remove-ui ")
        + update::QuoteArgument(self.parent_path().native()) + L" " + std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW startup{sizeof(STARTUPINFOW)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(worker.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, temp.c_str(), &startup, &process))
        throw std::runtime_error("无法启动卸载程序。");
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return 0;
}

int Run(const std::vector<std::wstring>& args) {
    const auto self = update::ExecutablePath();
    const auto report = [previous = std::string{}](const std::string& message, float) mutable {
        if (message != previous) Print(message, STD_ERROR_HANDLE);
        previous = message;
    };
    if (!_wcsicmp(self.filename().c_str(), L"Uninstall-PAL4Mods.exe") &&
        (args.empty() || (args.size() == 1 && args[0] == L"--silent")))
        return StartRemoval(self, !args.empty());
    if (args.empty()) return RunSetupUi({});
    if (args.size() == 3 && (args[0] == L"--remove-ui" || args[0] == L"--remove-silent")) {
        const auto parent = OpenProcess(SYNCHRONIZE, FALSE, std::stoul(args[2]));
        if (parent) {
            WaitForSingleObject(parent, 10000);
            CloseHandle(parent);
        }
        if (args[0] == L"--remove-ui") return RunSetupUi(args[1]);
        UninstallManager(args[1], report);
        return 0;
    }
    if (args.size() == 1 && args[0] == L"--detect") {
        auto rows = Json::array();
        for (const auto& game : DetectGames()) {
            rows.push_back({{"platform", PlatformName(game.platform)},
                            {"directory", update::Utf8(game.directory.native())}});
        }
        Print(rows.dump());
        return 0;
    }
    if (args.size() == 2 && args[0] == L"--check") return Check(args[1]);
    if (args.size() == 2 && args[0] == L"--uninstall") {
        UninstallManager(args[1], report);
        return 0;
    }
    if (args.size() >= 2 && args[0] == L"--install") {
        SetupOptions options{args[1]};
        for (size_t i = 2; i < args.size(); ++i) {
            if (args[i] == L"--tidy") options.tidy = true;
            else if (args[i] == L"--replace-dll") options.replace_dll = true;
            else if (args[i] == L"--accept-cpk-risk") options.accept_cpk_risk = true;
            else throw std::runtime_error("安装参数错误。");
        }
        InstallManager(options, report);
        return 0;
    }
    throw std::runtime_error("用法：--detect | --check 目录 | --install 目录 [--tidy] [--replace-dll] [--accept-cpk-risk] | --uninstall 目录");
}
}  // namespace
}  // namespace pal4::inject::launcher

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    using namespace pal4::inject;
    int count = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!argv || count < 1) return 1;
    const std::vector<std::wstring> args(argv + 1, argv + count);
    LocalFree(argv);
    try {
        return launcher::Run(args);
    } catch (const std::exception& problem) {
        if (args.empty() || args[0] == L"--remove-ui")
            MessageBoxW(nullptr, update::Wide(problem.what()).c_str(), L"PAL4Mods", MB_ICONERROR);
        else launcher::Print(problem.what(), STD_ERROR_HANDLE);
        return 1;
    }
}
