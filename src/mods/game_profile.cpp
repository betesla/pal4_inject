#include "game_profile.h"

#include <Windows.h>
#include <array>
#include <fstream>
#include <system_error>
#include <stdexcept>

#include "../launcher/update_manifest.h"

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
    if (fs::exists(target) && fs::equivalent(source, target)) {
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
                       const fs::path& marker) {
    const auto target = game / "d3d9.dll";
    const auto data = game / "pal4_inject";
    const auto source_hash = pal4::inject::update::Sha256(source);
    fs::create_directories(data);
    PlaceFile(payload / "pal4_inject" / "modhost.dll", data / "modhost.dll", true);
    if (fs::is_regular_file(payload / "pal4_inject" / "cli.exe")) {
        PlaceFile(payload / "pal4_inject" / "cli.exe", data / "cli.exe", true);
    }
    const bool present = fs::is_regular_file(target);
    if (!present || pal4::inject::update::Sha256(target) != source_hash) {
        PlaceFile(source, target, present);
    }
    auto temporary = marker;
    temporary += L".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << source_hash << '\n';
        if (!out) {
            throw std::runtime_error("Could not write the PAL4Plus proxy ownership record.");
        }
    }
    if (!MoveFileExW(temporary.c_str(), marker.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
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

bool InstallProxy(const fs::path& executable, const fs::path& payload_root, std::string& error) {
    try {
        if (!IdentifyGame(executable)) {
            throw std::runtime_error("This game executable does not have a verified PAL4 profile.");
        }
        const auto game_root = fs::canonical(executable).parent_path();
        const auto installed = game_root / "d3d9.dll";
        const auto source = fs::canonical(payload_root / "d3d9.dll");
        const auto marker = game_root / "pal4_inject" / "proxy-owner";
        if (!fs::is_regular_file(payload_root / "pal4_inject" / "modhost.dll")) {
            throw std::runtime_error("The PAL4Plus host package is incomplete.");
        }
        if (fs::exists(installed)) {
            const auto installed_hash = pal4::inject::update::Sha256(installed);
            const bool ours = fs::is_regular_file(marker) &&
                ReadProxyOwnershipHash(marker) == installed_hash;
            if (!ours && installed_hash != pal4::inject::update::Sha256(source)) {
                throw std::runtime_error("The game already has a different d3d9.dll.");
            }
        }
        InstallProxyFiles(source, payload_root, game_root, marker);
        error.clear();
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

}  // namespace pal4::mods
