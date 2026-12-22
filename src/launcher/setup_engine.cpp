#include "setup_engine.h"
#include "game_detection.h"
#include "game_directory.h"
#include "update_client.h"
#include "update_installer.h"
#include "../mods/game_profile.h"
#include "nlohmann/json.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <stdexcept>
#include <string_view>

#include <shellapi.h>
#include <softpub.h>
#include <urlmon.h>
#include <wintrust.h>

namespace pal4::inject::launcher {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Error = std::runtime_error;
constexpr std::array kTargets{
    "d3d9.dll", "PAL4Mods.exe", "mods/modhost.dll", "mods/cli.exe",
    "mods/THIRD_PARTY_NOTICES.txt", "mods/proxy-owner",
    "PAL4.exe", "Uninstall-PAL4Mods.exe"};
constexpr size_t kHostFiles = kTargets.size() - 2;
constexpr auto kState = "mods/.pal4mods-setup";
constexpr auto kGameUrl = "https://gitee.com/betesla/pal4_originalexe/releases/download/rw-1.1/PAL4.exe";
constexpr auto kVcRedistUrl = "https://aka.ms/vs/17/release/vc_redist.x86.exe";
constexpr std::uintmax_t kMinVcRedistBytes = 1024u * 1024u;
constexpr std::uintmax_t kMaxVcRedistBytes = 64u * 1024u * 1024u;

std::string Name(const fs::path& path) { return update::Utf8(path.native()); }

bool MicrosoftSigned(const fs::path& file) {
    WINTRUST_FILE_INFO file_info{};
    file_info.cbStruct = sizeof(file_info);
    file_info.pcwszFilePath = file.c_str();
    WINTRUST_DATA trust{};
    trust.cbStruct = sizeof(trust);
    trust.dwUIChoice = WTD_UI_NONE;
    trust.dwUnionChoice = WTD_CHOICE_FILE;
    trust.pFile = &file_info;
    trust.dwStateAction = WTD_STATEACTION_VERIFY;
    trust.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_NONE;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    bool valid = false;
    if (WinVerifyTrust(nullptr, &action, &trust) == ERROR_SUCCESS) {
        auto* data = WTHelperProvDataFromStateData(trust.hWVTStateData);
        auto* signer = data ? WTHelperGetProvSignerFromChain(data, 0, FALSE, 0) : nullptr;
        auto* cert = signer ? WTHelperGetProvCertFromChain(signer, 0) : nullptr;
        wchar_t publisher[128]{};
        if (cert && cert->pCert && CertGetNameStringW(cert->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE,
                                                      0, nullptr, publisher, _countof(publisher))) {
            const std::wstring_view name(publisher);
            valid = name.find(L"Microsoft Corporation") != std::wstring_view::npos;
        }
    }
    trust.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &action, &trust);
    return valid;
}

bool Present(const fs::path& path, bool directory = false) {
    const DWORD a = GetFileAttributesW(path.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) {
        const auto code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) return false;
        throw Error("无法检查：" + Name(path));
    }
    if ((a & FILE_ATTRIBUTE_REPARSE_POINT) || !!(a & FILE_ATTRIBUTE_DIRECTORY) != directory)
        throw Error("文件类型不符或为链接，已停止：" + Name(path));
    return true;
}

class SetupLock {
    HANDLE handle_ = CreateMutexW(nullptr, FALSE, L"Local\\PAL4ModsSetupTransaction");
public:
    SetupLock() {
        if (!handle_) throw Error("无法创建安装锁。");
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(handle_);
            throw Error("已有安装或卸载任务正在进行。");
        }
    }
    ~SetupLock() { CloseHandle(handle_); }
    SetupLock(const SetupLock&) = delete;
    SetupLock& operator=(const SetupLock&) = delete;
};

void CheckStopped(const fs::path& root) {
    if (update::IsGameRunning(root) || fs::exists(root / ".pal4plus-update/pending.json"))
        throw Error("请先退出游戏并完成进行中的更新。");
    for (const auto file : kTargets) {
        const auto path = root / file;
        if (!Present(path)) continue;
        const auto handle = CreateFileW(path.c_str(), GENERIC_READ | DELETE, FILE_SHARE_READ | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            throw Error("文件被占用或权限不足，请关闭管理器、游戏和更新程序：" + Name(path));
        CloseHandle(handle);
    }
}

void Move(const fs::path& from, const fs::path& to) {
    if (!MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH))
        throw Error("无法移动文件，请检查占用和权限：" + Name(from) + " → " + Name(to));
}

std::string_view Resource(int id) {
    const auto key = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    const auto size = key ? SizeofResource(nullptr, key) : 0;
    const auto bytes = size ? LockResource(LoadResource(nullptr, key)) : nullptr;
    if (!bytes) throw Error("安装包资源缺失，请使用完整 PAL4Mods 安装包。");
    return {static_cast<const char*>(bytes), size};
}

void Write(const fs::path& path, std::string_view data) {
    std::ofstream out(path, std::ios::binary);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.close();
    if (!out) throw Error("写入失败，请检查空间和权限：" + Name(path));
}

fs::path Slot(const fs::path& dir, size_t index, bool incoming = false) {
    return dir / ((incoming ? "new." : "old.") + std::to_string(index));
}

void PreparePayload(const fs::path& dir, const SetupProgress& report) {
    const auto manifest = update::ParseManifest(Resource(200));
    if (manifest.files.size() != kHostFiles) throw Error("安装包文件数不符。");
    for (size_t i = 0; i < kHostFiles; ++i) {
        const auto record = std::ranges::find(manifest.files, kTargets[i], &update::File::path);
        if (record == manifest.files.end()) throw Error("安装包文件清单不符。");
        const auto path = Slot(dir, i, true);
        Write(path, Resource(201 + static_cast<int>(i)));
        update::VerifyFile(path, record->size, record->sha256);
    }
    const auto self = update::ExecutablePath();
    const auto uninstaller = Slot(dir, kHostFiles + 1, true);
    fs::copy_file(self, uninstaller);
    update::VerifyFile(uninstaller, fs::file_size(self), update::Sha256(self));
    report("正在从 Gitee 下载 PAL4.exe…", 0.53f);
    const auto path = Slot(dir, kHostFiles, true);
    auto http = update::MakeHttpTransport();
    for (int attempt = 0; ; ++attempt) {
        try {
            http->Download(kGameUrl, path, mods::kOriginalGameSize, [&](std::uint64_t bytes) {
                report("正在下载并核对 PAL4.exe…", 0.53f + 0.29f * static_cast<float>(bytes) / mods::kOriginalGameSize);
            });
            update::VerifyFile(path, mods::kOriginalGameSize, mods::kOriginalGameSha256);
            break;
        } catch (const std::exception& problem) {
            if (attempt == 1) throw Error(std::string("PAL4.exe 下载或校验失败：") + problem.what());
            fs::remove(path);
            http->Reset();
        }
    }
}

std::wstring ActualName(const fs::path& path) {
    WIN32_FIND_DATAW data{};
    const auto handle = FindFirstFileW(path.c_str(), &data);
    if (handle == INVALID_HANDLE_VALUE) throw Error("无法读取文件名：" + Name(path));
    FindClose(handle);
    return data.cFileName;
}

Json Capture(const fs::path& root, bool had_mods, bool had_archive) {
    Json plan{{"schema", 1}, {"mods", had_mods}, {"archive", had_archive},
              {"tidy", HasGameDirectoryBackup(root / "PAL4.exe")},
              {"laa", Present(root / "PAL4-LAA.exe")}, {"files", Json::array()}};
    for (const auto file : kTargets) {
        const auto path = root / file;
        Json item = nullptr;
        if (Present(path)) {
            item = {{"name", update::Utf8(ActualName(path))}, {"size", fs::file_size(path)},
                    {"sha256", update::Sha256(path)}};
        }
        plan["files"].push_back(std::move(item));
    }
    return plan;
}

// The journal can only select the original spelling of a fixed target, never
// another destination. Validate all backups before restoring even one file.
fs::path Destination(const fs::path& root, size_t index, const Json& item) {
    auto path = root / kTargets[index];
    if (item.is_null()) return path;
    auto leaf = update::Wide(item.at("name").get<std::string>());
    if (leaf.find(L'\0') != leaf.npos || _wcsicmp(leaf.c_str(), path.filename().c_str()) != 0)
        throw Error("备份文件名异常。");
    return path.parent_path() / leaf;
}

Json ReadOriginal(const fs::path& dir) {
    if (!Present(dir / "plan.json") || fs::file_size(dir / "plan.json") > 65536)
        throw Error("找不到有效的安装记录，未更改游戏。");
    auto plan = Json::parse(std::ifstream(dir / "plan.json", std::ios::binary));
    const auto& files = plan.at("files");
    if (plan.at("schema") != 1 || !files.is_array() || files.size() != kTargets.size())
        throw Error("安装记录损坏，已保留全部备份。");
    for (const auto key : {"archive", "mods", "tidy", "laa"}) {
        if (!plan.at(key).is_boolean()) throw Error("安装记录不完整。");
    }
    for (size_t i = 0; i < files.size(); ++i) {
        const auto& item = files[i];
        const auto path = Slot(dir, i);
        if (Present(path) == item.is_null()) throw Error("原始备份不完整：" + Name(path));
        if (item.is_null()) continue;
        Destination({}, i, item);
        update::VerifyFile(path, item.at("size").get<uint64_t>(), item.at("sha256").get<std::string>());
    }
    return plan;
}

// Only retire our own numbered files; never recurse through the user's mods.
void Clean(const fs::path& dir) noexcept {
    for (size_t i = 0; i < kTargets.size(); ++i) {
        DeleteFileW(Slot(dir, i).c_str());
        DeleteFileW(Slot(dir, i, true).c_str());
    }
    DeleteFileW((dir / "plan.json").c_str());
    DeleteFileW((dir / fs::path(kSetupPlatformFile).filename()).c_str());
    RemoveDirectoryW(dir.c_str());
}

void Trim(const fs::path& root, bool mods, bool archive) {
    RemoveDirectoryW((root / kState).c_str());
    if (!archive) RemoveDirectoryW((root / "mods/rootelse").c_str());
    if (!mods) RemoveDirectoryW((root / "mods").c_str());
}

void Transaction(const fs::path& root, const SetupOptions* install, const SetupProgress& report) {
    const auto state = root / kState;
    const auto original = state / "original";
    const auto pending = state / "pending";
    const auto exe = root / "PAL4.exe";
    const auto platform_file = root / kSetupPlatformFile;
    const auto next_platform = pending / platform_file.filename();
    const bool had_mods = Present(root / "mods", true);
    const bool had_archive = Present(root / "mods/rootelse", true);
    const bool existing = Present(state, true);
    const bool repair = Present(original, true);
    const bool first = install && !repair;
    if (Present(pending, true))
        throw Error("检测到未完成的操作，已保护现场，勿删除：" + Name(pending));
    if (existing && !repair) throw Error("安装记录缺失，已保留现有目录：" + Name(state));
    if (!install && !repair) throw Error("该目录没有 PAL4Mods 安装备份。");
    CheckStopped(root);
    const Json baseline = repair ? ReadOriginal(original) : Json{};
    if (install && !install->replace_dll && HasDllConflict(root))
        throw Error("检测到 d3d9.dll 或 mods/modhost.dll 冲突，需确认备份并替换。");

    try {
        if (!had_mods && !fs::create_directory(root / "mods")) throw Error("游戏目录已变化，请重新检查。");
        if (!existing && !fs::create_directory(state)) throw Error("备份目录已变化，请重新检查。");
        if (!fs::create_directory(pending)) throw Error("无法建立临时备份目录。");
    } catch (...) {
        if (!existing) Trim(root, had_mods, had_archive);
        throw;
    }
    Json before;
    std::array<fs::path, kTargets.size()> old_names, new_names;
    std::array<bool, kTargets.size()> saved{}, placed{};
    bool tidied = false;
    try {
        if (install) {
            if (repair) Present(platform_file);
            Write(next_platform, PlatformId(install->platform));
            PreparePayload(pending, report);
        } else {
            report("正在核对原始文件备份…", 0.25f);
            for (size_t i = 0; i < kTargets.size(); ++i) {
                const auto& item = baseline.at("files")[i];
                if (item.is_null()) continue;
                const auto copy = Slot(pending, i, true);
                fs::copy_file(Slot(original, i), copy);
                update::VerifyFile(copy, item.at("size").get<uint64_t>(), item.at("sha256").get<std::string>());
            }
        }
        CheckStopped(root);
        if (install && !install->replace_dll && HasDllConflict(root))
            throw Error("检测到新的 DLL 冲突，请重新检查。");
        before = Capture(root, had_mods, had_archive);
        Write(pending / "plan.json", before.dump());
        if (!install && !baseline.at("tidy").get<bool>() && HasGameDirectoryBackup(exe)) {
            report("正在还原清爽目录…", 0.5f);
            RestoreSetupArchive(root);
        }
        report(install ? "正在备份原文件并安装…" : "正在还原安装前的文件…", 0.85f);
        for (size_t i = 0; i < kTargets.size(); ++i) {
            const auto& old = before.at("files")[i];
            old_names[i] = Destination(root, i, old);
            new_names[i] = install ? root / kTargets[i] : Destination(root, i, baseline.at("files")[i]);
            if (!old.is_null()) {
                Move(old_names[i], Slot(pending, i));
                saved[i] = true;
                update::VerifyFile(Slot(pending, i), old.at("size").get<uint64_t>(), old.at("sha256").get<std::string>());
            }
            if (install || !baseline.at("files")[i].is_null()) {
                Move(Slot(pending, i, true), new_names[i]);
                placed[i] = true;
            }
        }
        if (install && install->tidy && !HasGameDirectoryBackup(exe)) {
            report("正在整理游戏目录…", 0.95f);
            tidied = TidyGameDirectory(exe) > 0;
        }
        // Commit provenance only after every other step succeeds. A repair may
        // change the selected source, never the original files or restore plan.
        if (first) {
            Move(pending, original);
        } else if (install && !MoveFileExW(next_platform.c_str(), platform_file.c_str(),
                                          MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            throw Error("无法记录安装来源，已停止安装。");
        }
    } catch (...) {
        try {
            if (tidied) RestoreGameDirectory(exe);
            for (size_t i = kTargets.size(); i-- > 0;) {
                if (placed[i]) Move(new_names[i], Slot(pending, i, true));
                if (saved[i]) Move(Slot(pending, i), old_names[i]);
            }
        } catch (...) {
            throw Error("文件被占用，回滚未完成。已保留备份：" + Name(pending));
        }
        Clean(pending);
        Trim(root, had_mods, had_archive);
        throw;
    }
    if (!first) Clean(pending);
    if (!install) {
        const auto laa = root / "PAL4-LAA.exe";
        if (!baseline.at("laa").get<bool>() && mods::IdentifyRunningGame(laa)) DeleteFileW(laa.c_str());
        Clean(original);
        Trim(root, baseline.at("mods").get<bool>(), baseline.at("archive").get<bool>());
    }
    report(install ? "安装完成" : "卸载完成", 1.0f);
}
}  // namespace

bool HasDllConflict(const fs::path& root) {
    Present(root / "mods", true);
    const auto proxy = root / kTargets[0];
    const auto host = root / kTargets[2];
    const auto owner = root / kTargets[5];
    const bool has_proxy = Present(proxy);
    const bool has_host = Present(host);
    if (!has_host && !has_proxy) return false;
    if (!has_proxy || !Present(owner) || fs::file_size(owner) > 128) return true;
    std::ifstream file(owner);
    std::string hash;
    std::getline(file, hash);
    if (hash != update::Sha256(proxy)) return true;
    if (!has_host) return false;
    const auto manifest = update::ParseManifest(Resource(200));
    const auto record = std::ranges::find(manifest.files, kTargets[2], &update::File::path);
    return record == manifest.files.end() || update::Sha256(host) != record->sha256;
}

void InstallManager(const SetupOptions& options, const SetupProgress& progress) {
    const SetupLock lock;
    if (options.directory.empty() || !Present(options.directory, true)) throw Error("请选择游戏目录。");
    const auto root = fs::canonical(options.directory);
    if (root == root.root_path() || !Present(root / "gamedata", true)) throw Error("请选择包含 gamedata 的游戏目录。");
    const auto rows = CheckGameCpks(root, [&](size_t done, size_t total, const CpkResult& result) {
        progress("正在校验 " + result.name, 0.5f * static_cast<float>(done) / static_cast<float>(total));
    });
    if (const auto warnings = CpkWarnings(rows); !warnings.empty()) {
        if (!options.reviewed_cpks.empty() && options.reviewed_cpks != rows)
            throw Error("CPK 校验结果已变化，游戏可能崩溃。请重新检查并确认后再安装。");
        if (!options.accept_cpk_risk)
            throw Error("CPK 校验未通过：" + warnings + "。游戏可能崩溃。" + CpkRepairAdvice(options.platform) +
                        "如接受崩溃风险，请加 --accept-cpk-risk 继续安装。");
        progress("已接受崩溃风险，继续安装：" + warnings, 0.5f);
    }
    Transaction(root, &options, progress);
}

std::filesystem::path VcRedistTargetPath() {
    return fs::temp_directory_path() / L"PAL4Mods" / L"vc_redist.x86.exe";
}

std::filesystem::path DownloadVcRedist(const SetupProgress& progress) {
    const auto target = VcRedistTargetPath();
    std::error_code ec;
    fs::create_directories(target.parent_path(), ec);
    if (ec) throw Error("无法创建运行库下载目录：" + Name(target.parent_path()));
    fs::remove(target, ec);
    if (progress) progress("正在从 Microsoft 官方地址下载 vc_redist.x86.exe…", -1.0f);
    const HRESULT hr = URLDownloadToFileW(nullptr, L"https://aka.ms/vs/17/release/vc_redist.x86.exe",
                                          target.c_str(), 0, nullptr);
    if (FAILED(hr)) {
        fs::remove(target, ec);
        throw Error("下载 vc_redist.x86.exe 失败。请检查网络后重试，或手动打开 "
                    "https://aka.ms/vs/17/release/vc_redist.x86.exe 下载。");
    }
    if (!fs::is_regular_file(target, ec) || ec) {
        throw Error("下载的 vc_redist.x86.exe 不存在。");
    }
    const auto size = fs::file_size(target, ec);
    if (ec || size < kMinVcRedistBytes || size > kMaxVcRedistBytes) {
        fs::remove(target, ec);
        throw Error("下载的 vc_redist.x86.exe 大小异常，已删除。");
    }
    if (!MicrosoftSigned(target)) {
        fs::remove(target, ec);
        throw Error("下载的 vc_redist.x86.exe 未通过 Microsoft 数字签名校验，已删除。");
    }
    if (progress) progress("vc_redist.x86.exe 下载完成并通过 Microsoft 签名校验。", 1.0f);
    return target;
}

void RunVcRedist(const fs::path& installer) {
    if (installer.empty()) throw Error("没有指定 vc_redist.x86.exe。");
    std::error_code ec;
    if (!fs::is_regular_file(installer, ec) || ec) {
        throw Error("找不到 vc_redist.x86.exe：" + Name(installer));
    }
    if (!MicrosoftSigned(installer)) {
        throw Error("所选文件未通过 Microsoft 数字签名校验，已拒绝运行。");
    }
    const auto directory = installer.parent_path();
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOCLOSEPROCESS;
    info.lpVerb = L"runas";
    info.lpFile = installer.c_str();
    info.lpDirectory = directory.c_str();
    info.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&info)) {
        const auto code = GetLastError();
        if (code == ERROR_CANCELLED) throw Error("已取消管理员授权，未运行 vc_redist.x86.exe。");
        throw Error("无法运行 vc_redist.x86.exe，请手动双击运行。");
    }
    if (info.hProcess) CloseHandle(info.hProcess);
}

void UninstallManager(const fs::path& root, const SetupProgress& progress) {
    const SetupLock lock;
    if (root.empty() || !Present(root, true) || fs::canonical(root) == root.root_path())
        throw Error("找不到游戏目录。");
    // Broken or missing resources must never prevent uninstall.
    Transaction(fs::canonical(root), nullptr, progress);
}
}  // namespace pal4::inject::launcher
