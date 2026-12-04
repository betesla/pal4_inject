#include "game_profile.h"

#include <Windows.h>
#include <array>
#include <fstream>
#include <system_error>
#include <stdexcept>

#include "../launcher/update_manifest.h"
#include "pal4inject/runtime_paths.h"

namespace pal4::mods {
namespace fs = std::filesystem;

namespace {
constexpr std::array kVerifiedProfiles{
    GameProfile{"pal4_rw_11", "PAL4 RW 1.1",
        "9b7f7824b47cb6a06893a544323bb4f9692a79321a052aeabb341ce4035f88c3"},
};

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

namespace {

bool ProvisionProxy(const fs::path& executable, const fs::path& payload_root,
                    std::string& error, bool keep_installed_host) {
    try {
        if (!IdentifyGame(executable)) {
            throw std::runtime_error("This game executable does not have a verified PAL4 profile.");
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
