#include "bundled_mods.h"

#include <array>
#include <fstream>
#include <span>
#include <stdexcept>
#include <vector>

#include <Windows.h>

#include "../mods/store.h"
#include "launcher_resources.h"
#include "pal4inject/product_identity.h"
#include "pal4inject/runtime_paths.h"

namespace pal4::inject::launcher {
namespace {

namespace fs = std::filesystem;

bool SkipsBundledMods(const fs::path& directory) {
    return fs::exists(PackagedPayloadDirectory(directory) / "skip-official-mods");
}

class LauncherResources {
public:
    explicit LauncherResources(const fs::path& directory)
        : module_(LoadLibraryExW((directory / kLauncherExecutableName).c_str(), nullptr,
                                 LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE)) {}
    ~LauncherResources() { if (module_) FreeLibrary(module_); }
    LauncherResources(const LauncherResources&) = delete;
    LauncherResources& operator=(const LauncherResources&) = delete;

    std::span<const char> Read(WORD id) const {
        if (!module_) return {};
        constexpr WORD raw_resource = 10;
        const auto resource = FindResourceW(module_, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(raw_resource));
        if (!resource) return {};
        const auto data = static_cast<const char*>(LockResource(LoadResource(module_, resource)));
        return data ? std::span<const char>{data, SizeofResource(module_, resource)} : std::span<const char>{};
    }

private:
    HMODULE module_;
};

class TemporaryBundle {
public:
    TemporaryBundle() {
        std::array<wchar_t, MAX_PATH> directory{}, file{};
        const DWORD length = GetTempPathW(static_cast<DWORD>(directory.size()), directory.data());
        if (!length || length >= directory.size() || !GetTempFileNameW(directory.data(), L"P4M", 0, file.data())) {
            throw std::runtime_error("无法创建预装 MOD 的临时文件。");
        }
        path = file.data();
    }
    ~TemporaryBundle() {
        std::error_code error;
        fs::remove(path, error);
    }
    TemporaryBundle(const TemporaryBundle&) = delete;
    TemporaryBundle& operator=(const TemporaryBundle&) = delete;

    fs::path path;
};

}  // namespace

bool HasBundledMods(const fs::path& manager_directory) {
    if (SkipsBundledMods(manager_directory)) return false;
    const LauncherResources resources(manager_directory);
    return !resources.Read(IDR_DEFAULT_MOD_BUNDLE).empty();
}

bool ProvisionBundledMods(const fs::path& executable, const fs::path& manager_directory) {
    const auto game = fs::weakly_canonical(executable);
    if (fs::exists(InstalledModsDirectory(game.parent_path()) / "state.json") ||
        SkipsBundledMods(manager_directory) || SkipsBundledMods(game.parent_path())) return false;
    const LauncherResources resources(manager_directory);
    const auto bundle = resources.Read(IDR_DEFAULT_MOD_BUNDLE);
    if (bundle.empty()) return false;
    const auto approved = resources.Read(IDR_DEFAULT_MOD_APPROVALS);
    if (approved.empty() || approved.size() > 4096 || bundle.size() > 3072ULL * 1024 * 1024) {
        throw std::runtime_error("启动器内置 MOD 数据无效。");
    }
    const auto list = nlohmann::json::parse(approved.begin(), approved.end());
    if (!list.is_array() || list.empty() || list.size() > 40) {
        throw std::runtime_error("启动器内置 MOD 的作者清单无效。");
    }
    std::vector<mods::AuthorApproval> approvals;
    approvals.reserve(list.size());
    for (const auto& entry : list) {
        approvals.push_back({entry.at("id").get<std::string>(), entry.at("public_key").get<std::string>()});
    }
    const TemporaryBundle archive;
    {
        std::ofstream file(archive.path, std::ios::binary);
        file.write(bundle.data(), static_cast<std::streamsize>(bundle.size()));
        file.close();
        if (!file) throw std::runtime_error("无法写入预装 MOD 的临时文件。");
    }
    return mods::Store::ForGame(game, manager_directory).InstallInitialBundle(archive.path, approvals);
}

}  // namespace pal4::inject::launcher
