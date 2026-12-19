#include "game_profile.h"

#include <Windows.h>
#include <array>
#include <fstream>
#include <system_error>
#include <stdexcept>

#include "../launcher/update_client.h"
#include "pal4inject/runtime_paths.h"

namespace pal4::mods {
namespace fs = std::filesystem;
namespace updater = pal4::inject::update;

namespace {
constexpr GameProfile kOriginalGameProfile{"pal4_rw_11", "PAL4 RW 1.1",
    "9b7f7824b47cb6a06893a544323bb4f9692a79321a052aeabb341ce4035f88c3"};
constexpr std::array kVerifiedProfiles{
    kOriginalGameProfile,
};

// Same code and RVAs, with just IMAGE_FILE_LARGE_ADDRESS_AWARE set.
constexpr GameProfile kLaaProfile{kOriginalGameProfile.id, "PAL4 RW 1.1 LAA",
    "cb43d617bbb473b0fbfd67acbb7067a74004109adc6ca3388b93af4f16e04858", true};
constexpr wchar_t kLaaName[] = L"PAL4-LAA.exe";

constexpr char kGameExecutableUrl[] =
    "https://gitee.com/betesla/pal4_originalexe/releases/download/rw-1.1/PAL4.exe";
constexpr std::uint64_t kGameExecutableSize = 5406720;

// Stage beside the target so the only write to PAL4.exe is a same-volume,
// no-replace rename. GetTempFileNameW reserves the temporary name exclusively.
class TemporaryExecutable {
public:
    explicit TemporaryExecutable(const fs::path& parent) {
        if (!GetTempFileNameW(parent.c_str(), L"P4E", 0, path)) {
            throw std::runtime_error("无法在游戏目录创建临时文件，请检查写入权限。");
        }
    }
    ~TemporaryExecutable() { DeleteFileW(path); }
    TemporaryExecutable(const TemporaryExecutable&) = delete;
    TemporaryExecutable& operator=(const TemporaryExecutable&) = delete;

    wchar_t path[MAX_PATH]{};
};

void DownloadGameExecutable(const fs::path& executable) {
    try {
        auto transport = updater::MakeHttpTransport();
        transport->Download(kGameExecutableUrl, executable, kGameExecutableSize, [](std::uint64_t) {});
        updater::VerifyFile(executable, kGameExecutableSize, kOriginalGameProfile.sha256);
    } catch (const std::exception& problem) {
        throw std::runtime_error("从 Gitee 获取原版 PAL4.exe 失败：" + std::string(problem.what()) +
            "可以重试，或手动放回原版 RW 1.1 的 PAL4.exe。");
    }
}

std::string ReadProxyOwnershipHash(const fs::path& marker) {
    std::ifstream in(marker);
    std::string hash;
    std::getline(in, hash);
    return hash;
}

void PlaceFile(const fs::path& source, const fs::path& target, bool replace) {
    if (fs::is_regular_file(target) &&
        (fs::equivalent(source, target) ||
            pal4::inject::update::Sha256(source) == pal4::inject::update::Sha256(target))) {
        return;
    }
    auto temporary = target;
    temporary += L".pal4plus-" + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    fs::copy_file(source, temporary, fs::copy_options::overwrite_existing);
    if (!MoveFileExW(temporary.c_str(), target.c_str(),
                     MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0))) {
        const auto code = GetLastError();
        std::error_code ignored;
        fs::remove(temporary, ignored);
        throw std::system_error(static_cast<int>(code), std::system_category(), "Install PAL4Plus file");
    }
}

void PlaceMissingExecutable(const fs::path& legacy_source, const fs::path& target) {
    const TemporaryExecutable temporary(target.parent_path());
    if (fs::symlink_status(legacy_source).type() == fs::file_type::not_found) {
        DownloadGameExecutable(temporary.path);
    } else {
        if (!fs::is_regular_file(legacy_source)) {
            throw std::runtime_error("启动器旁旧版附带的 PAL4.exe 不是有效文件。");
        }
        fs::copy_file(legacy_source, temporary.path, fs::copy_options::overwrite_existing);
        if (!IdentifyGame(temporary.path)) {
            throw std::runtime_error("启动器旁旧版附带的 PAL4.exe 未通过原版 RW 1.1 指纹校验，未安装。");
        }
    }
    if (MoveFileExW(temporary.path, target.c_str(), MOVEFILE_WRITE_THROUGH)) return;

    const auto code = GetLastError();
    // Another installer may have placed the same verified file while we copied it.
    if (IdentifyGame(target)) return;
    if (fs::symlink_status(target).type() != fs::file_type::not_found) {
        throw std::runtime_error("游戏目录中已有不同的 PAL4.exe，已保留原文件。");
    }
    throw std::runtime_error("无法补装 PAL4.exe，请检查游戏目录写入权限（Windows 错误 " +
        std::to_string(code) + "）。");
}

void InstallProxyFiles(const fs::path& source, const fs::path& payload, const fs::path& game,
                       const fs::path& marker, const std::string& source_hash, bool replace_proxy) {
    const auto target = game / "d3d9.dll";
    const auto data = pal4::inject::PackagedPayloadDirectory(game);
    const auto payload_data = pal4::inject::PackagedPayloadDirectory(payload);
    fs::create_directories(data);
    PlaceFile(payload_data / "modhost.dll", data / "modhost.dll", true);
    for (const auto* file : {"cli.exe", "THIRD_PARTY_NOTICES.txt"}) {
        if (fs::is_regular_file(payload_data / file)) {
            PlaceFile(payload_data / file, data / file, true);
        }
    }
    PlaceFile(source, target, replace_proxy);
    if (ReadProxyOwnershipHash(marker) == source_hash) return;

    auto temporary = marker;
    temporary += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << source_hash << '\n';
        if (!out) {
            throw std::runtime_error("Could not write the PAL4Plus proxy ownership record.");
        }
    }
    if (!MoveFileExW(temporary.c_str(), marker.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        throw std::runtime_error("Could not save the PAL4Plus proxy ownership record.");
    }
}
}

const GameProfile* IdentifyGame(const fs::path& executable) noexcept {
    try {
        const auto hash = pal4::inject::update::Sha256(executable);
        for (const auto& profile : kVerifiedProfiles) {
            if (hash == profile.sha256) {
                return &profile;
            }
        }
    } catch (...) {}
    return nullptr;
}

const GameProfile* IdentifyRunningGame(const fs::path& executable) noexcept {
    try {
        if (CompareStringOrdinal(executable.filename().c_str(), -1, kLaaName, -1, TRUE) == CSTR_EQUAL)
            return updater::Sha256(executable) == kLaaProfile.sha256 ? &kLaaProfile : nullptr;
        return IdentifyGame(executable);
    } catch (...) { return nullptr; }
}

fs::path LaunchExecutable(const fs::path& original, bool laa) {
    if (!laa) return original;
    BOOL wow64 = FALSE;
    if (!IsWow64Process(GetCurrentProcess(), &wow64) || !wow64)
        throw std::runtime_error("4GB 内存支持需要 64 位 Windows。");
    if (!IdentifyGame(original)) throw std::runtime_error("原版 RW 1.1 程序校验失败。");
    const auto target = original.parent_path() / kLaaName;
    if (fs::symlink_status(target).type() == fs::file_type::not_found) {
        const TemporaryExecutable temp(original.parent_path());
        // Read the verified build into memory. Never open the source or a pre-existing
        // destination for writing, even when another launcher starts concurrently.
        std::ifstream input(original, std::ios::binary);
        std::string image(kGameExecutableSize, 0);
        if (!input.read(image.data(), image.size()))
            throw std::runtime_error("无法读取原版游戏程序。");
        // The allowlisted RW 1.1 PE header begins at 0x150.
        constexpr size_t flags = 0x150 + sizeof(DWORD) + offsetof(IMAGE_FILE_HEADER, Characteristics);
        image[flags] |= IMAGE_FILE_LARGE_ADDRESS_AWARE;
        std::ofstream out(temp.path, std::ios::binary | std::ios::trunc);
        out.write(image.data(), image.size());
        out.close();
        if (!out || updater::Sha256(temp.path) != kLaaProfile.sha256)
            throw std::runtime_error("4GB 副本生成或校验失败，请检查写入权限和磁盘空间。");
        if (!MoveFileExW(temp.path, target.c_str(), MOVEFILE_WRITE_THROUGH) && !fs::exists(target))
            throw std::runtime_error("无法在游戏目录保存 PAL4-LAA.exe。");
    }
    if (fs::symlink_status(target).type() != fs::file_type::regular ||
        IdentifyRunningGame(target) != &kLaaProfile)
        throw std::runtime_error("PAL4-LAA.exe 校验失败，已保留该文件。请将其移走重试，或关闭 4GB 内存支持。");
    return target;
}

bool HasGameResources(const fs::path& directory) {
    std::error_code error;
    const auto resources = directory / "gamedata";
    return fs::is_regular_file(resources / "ui.cpk", error) &&
           fs::is_regular_file(resources / "script.cpk", error);
}

bool PrepareGameExecutable(const fs::path& executable, const fs::path& payload_root, std::string& error) {
    try {
        if (executable.empty()) throw std::runtime_error("请选择原版游戏目录。");
        const auto target = fs::absolute(executable).lexically_normal();
        if (!IdentifyGame(target)) {
            if (fs::symlink_status(target).type() != fs::file_type::not_found) {
                throw std::runtime_error("现有游戏程序与原版 RW 1.1 指纹不符，已保留原文件。");
            }
            if (CompareStringOrdinal(target.filename().c_str(), -1, L"PAL4.exe", -1, TRUE) != CSTR_EQUAL) {
                throw std::runtime_error("只可补装缺少的 PAL4.exe，不会修改 launch.exe 或其他程序。");
            }
            if (!HasGameResources(target.parent_path())) {
                throw std::runtime_error("目录中缺少原版游戏资源，请选择实际游戏目录，而不是宿主包的解压目录。");
            }
            PlaceMissingExecutable(payload_root / "PAL4.exe", target);
        }
        error.clear();
        return true;
    } catch (const std::exception& problem) {
        error = problem.what();
        return false;
    }
}

namespace {

bool ProvisionProxy(const fs::path& executable, const fs::path& payload_root,
                    std::string& error, bool keep_installed_host) {
    try {
        if (keep_installed_host) {
            if (!IdentifyGame(executable)) {
                throw std::runtime_error("This game executable does not have a verified PAL4 profile.");
            }
        } else if (!PrepareGameExecutable(executable, payload_root, error)) {
            return false;
        }
        const auto game_root = fs::canonical(executable).parent_path();
        const auto installed = game_root / "d3d9.dll";
        const auto game_data = pal4::inject::PackagedPayloadDirectory(game_root);
        const auto source = payload_root / "d3d9.dll";
        const auto marker = game_data / "proxy-owner";
        const bool installed_exists = fs::exists(installed);
        const auto installed_hash = installed_exists ? pal4::inject::update::Sha256(installed) : std::string{};
        const bool owned = installed_exists && ReadProxyOwnershipHash(marker) == installed_hash;
        if (keep_installed_host && owned && fs::is_regular_file(game_data / "modhost.dll")) {
            error.clear();
            return true;
        }

        if (!fs::is_regular_file(source) ||
            !fs::is_regular_file(pal4::inject::PackagedPayloadDirectory(payload_root) / "modhost.dll")) {
            throw std::runtime_error("缺少 PAL4Plus 宿主文件，请使用完整的宿主包。");
        }
        const auto source_hash = pal4::inject::update::Sha256(source);
        if (installed_exists && !owned) {
            const auto legacy_marker = game_root / pal4::inject::kLegacyDataDirectoryName / "proxy-owner";
            const bool legacy_owned = !fs::exists(marker) && ReadProxyOwnershipHash(legacy_marker) == installed_hash;
            const bool verified_copy = !fs::equivalent(source, installed) && installed_hash == source_hash;
            if (!legacy_owned && !verified_copy) {
                throw std::runtime_error("游戏目录已有其他 d3d9.dll，已保留原文件。");
            }
        }
        InstallProxyFiles(source, payload_root, game_root, marker, source_hash, installed_exists);
        error.clear();
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

}  // namespace

bool InstallProxy(const fs::path& executable, const fs::path& payload_root, std::string& error) {
    return ProvisionProxy(executable, payload_root, error, false);
}

bool EnsureProxy(const fs::path& executable, const fs::path& payload_root, std::string& error) {
    return ProvisionProxy(executable, payload_root, error, true);
}

}  // namespace pal4::mods
