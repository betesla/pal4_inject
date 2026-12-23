#include "game_detection.h"
#include "update_manifest.h"
#include "nlohmann/json.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <string_view>
#include <utility>
#include <windows.h>

namespace pal4::inject::launcher {
namespace {
namespace fs = std::filesystem;

// SHA-256 of the matching Steam 681820, Cube 1000001 and WeGame 2000153 resources.
constexpr struct OriginalCpk { const char* name; const char* hash; } kOriginals[] = {
    {"2d.cpk", "bb81ec340d353b294e4ad8bbe4acd9073b3bd4844292a4081ebd6af25e271d0f"},
    {"database.cpk", "b093dc0cf3d82613a9d54759e3235ea4f8332b016fc5ea9a0063478df03dfc2b"},
    {"Effect.cpk", "ea9edf4bcfc4e6e0f1495b5593acaaa33653b6ed05c37f2f3bc1f212a048d3af"},
    {"MatFX.cpk", "c877b02309d142cdc1458f5ea71f0978c4f1788ef9a79d32440f00db7c45ee72"},
    {"PALActor.cpk", "f6e21ad2feac3dd37f4d912735f14f72c00a875bc3106573f039f3d3f24f697a"},
    {"palobject.cpk", "bd229ba44f72df14695ea06bc41a18c06ebd345200a2e0f4ad816d3bab1373b7"},
    {"palweapon.cpk", "75a7bc62e9b7f442b6826309f4d1306c3bd0ce0e6b36e5dce587a21cb601eab8"},
    {"scenedata.cpk", "a1321ad35f806d445fd965982712575b4867e0367975403a55c98ff3e5c071db"},
    {"script.cpk", "1048eee567938dd3ca29a5d6279e2e7436bdb347988554ec888f5adf744afe06"},
    {"ui.cpk", "a81ae971616af98dd8550100bc9607fd2f4238a097f2ea1db55f24754bee7522"},
    {"VideoA.cpk", "293d7de0fe18d9266b61176dd8316c8fb305006dca59acd4ad64c917fb6e3348"},
    {"videob.cpk", "443f497bc743d0a7c971b2167cd3cc30cf73eef80bb3e484bb5134eac76ba502"},
};

std::wstring Decode(std::string_view text, UINT page) {
    if (text.empty() || text.find('\0') != text.npos) return {};
    const int size = static_cast<int>(text.size());
    const int count = MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, text.data(), size, nullptr, 0);
    if (!count) return {};
    std::wstring result(count, L'\0');
    MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, text.data(), size, result.data(), count);
    return result;
}

std::string ReadMetadata(const fs::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = static_cast<std::streamoff>(input.tellg());
    if (size <= 0 || size > 4 * 1024 * 1024) return {};
    std::string data(static_cast<std::size_t>(size), '\0');
    input.seekg(0);
    if (!input.read(data.data(), size)) return {};
    return data;
}

// Valve's KeyValues format uses quoted strings and braces. Read scalar pairs
// only; both old numbered library paths and current nested "path" keys occur.
template<class Visitor>
void ReadValvePairs(const fs::path& path, Visitor visit) {
    const auto text = ReadMetadata(path);
    std::string key;
    for (std::size_t i = 0; i < text.size();) {
        const char c = text[i++];
        if (c == '{' || c == '}') key.clear();
        if (c == '/' && i < text.size() && text[i] == '/') {
            i = text.find('\n', i);
            continue;
        }
        if (c != '"') continue;
        std::string value;
        while (i < text.size() && text[i] != '"') {
            if (text[i] == '\\' && i + 1 < text.size() && (text[i+1] == '\\' || text[i+1] == '"')) ++i;
            value += text[i++];
        }
        if (i == text.size()) break;
        ++i;
        if (key.empty()) key = std::move(value);
        else {
            visit(key, value);
            key.clear();
        }
    }
}

fs::path SteamGame(const fs::path& library) {
    const auto apps = library / L"steamapps";
    std::string id;
    fs::path folder;
    ReadValvePairs(apps / L"appmanifest_681820.acf", [&](const std::string& key, const std::string& value) {
        if (key == "appid") id = value;
        if (key == "installdir") folder = Decode(value, CP_UTF8);
    });
    if (id != "681820" || folder.empty() || folder.has_parent_path() || folder == "." || folder == "..") return {};
    return apps / L"common" / folder;
}

fs::path CubeGame(const fs::path& client) {
    const auto apps = client / L"games/apps";
    const auto text = ReadMetadata(apps / L"app_1000001.manifest");
    auto decoded = Decode(text, CP_UTF8);
    if (decoded.empty()) decoded = Decode(text, 936);
    if (decoded.empty()) return {};
    const auto doc = nlohmann::json::parse(decoded, nullptr, false);
    if (!doc.is_object() || !doc.contains("appid") ||
        (doc["appid"] != 1000001 && doc["appid"] != "1000001")) return {};
    return apps / L"1000001";
}

struct RegistryKey {
    HKEY value = nullptr;
    ~RegistryKey() { if (value) RegCloseKey(value); }
};

std::wstring RegistryString(HKEY key, const wchar_t* subkey, const wchar_t* field) {
    constexpr DWORD flags = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ;
    DWORD bytes = 0;
    if (RegGetValueW(key, subkey, field, flags, nullptr, nullptr, &bytes) != ERROR_SUCCESS ||
        bytes == 0 || bytes > 65536) return {};
    std::wstring result(bytes / sizeof(wchar_t), L'\0');
    if (RegGetValueW(key, subkey, field, flags, nullptr, result.data(), &bytes) != ERROR_SUCCESS) return {};
    result.resize(wcslen(result.c_str()));
    if (result.size() >= 2 && result.front() == '"' && result.back() == '"')
        result = result.substr(1, result.size() - 2);
    return result;
}

void AddRoot(std::vector<fs::path>& roots, const fs::path& path) {
    if (!path.is_absolute()) return;
    const auto normalized = path.lexically_normal();
    if (std::none_of(roots.begin(), roots.end(), [&](const auto& root) {
        return !_wcsicmp(root.c_str(), normalized.c_str());
    })) roots.push_back(normalized);
}

void ReadPlatformRoots(HKEY hive, REGSAM view, PlatformRoots& roots) {
    RegistryKey steam;
    if (RegOpenKeyExW(hive, L"Software\\Valve\\Steam", 0, KEY_QUERY_VALUE | view, &steam.value) == ERROR_SUCCESS) {
        AddRoot(roots.steam_clients, RegistryString(steam.value, nullptr, L"SteamPath"));
        AddRoot(roots.steam_clients, RegistryString(steam.value, nullptr, L"InstallPath"));
    }
    RegistryKey uninstall;
    if (RegOpenKeyExW(hive, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", 0,
                      KEY_READ | view, &uninstall.value) != ERROR_SUCCESS) return;
    for (DWORD i = 0;; ++i) {
        wchar_t subkey[256]{};
        DWORD length = static_cast<DWORD>(std::size(subkey));
        if (RegEnumKeyExW(uninstall.value, i, subkey, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        const auto name = RegistryString(uninstall.value, subkey, L"DisplayName");
        if (name.starts_with(L"方块游戏平台") || std::wstring_view(subkey).starts_with(L"方块游戏平台")) {
            AddRoot(roots.cube_clients, RegistryString(uninstall.value, subkey, L"InstallLocation"));
        } else if (name == L"仙剑奇侠传四 配音版" || std::wstring_view(subkey) == L"仙剑奇侠传四 配音版") {
            AddRoot(roots.wegame_installs, RegistryString(uninstall.value, subkey, L"InstallSource"));
            AddRoot(roots.wegame_installs, RegistryString(uninstall.value, subkey, L"InstallLocation"));
        }
    }
}
}  // namespace

std::string PlatformName(GamePlatform platform) {
    switch (platform) {
    case GamePlatform::steam: return "Steam";
    case GamePlatform::cube: return "方块游戏";
    case GamePlatform::wegame: return "WeGame";
    default: return "手动选择";
    }
}

std::string CpkRepairAdvice(GamePlatform platform) {
    constexpr auto steam = "Steam：库 > 右键《仙剑奇侠传四》 > 属性 > 已安装文件 > 验证游戏文件的完整性。";
    constexpr auto cube = "方块游戏：《仙剑奇侠传四配音版》主界面 > 右下角「修复文件」。";
    constexpr auto wegame = "WeGame：首页 > 左侧右键《仙剑奇侠传四》 > 游戏修复（或「修复」）。"
                            "若无此项，请先备份存档，再从 WeGame 重装游戏。";
    switch (platform) {
    case GamePlatform::steam: return steam;
    case GamePlatform::cube: return cube;
    case GamePlatform::wegame: return wegame;
    default: return std::string("请按原购买平台选择修复路径：\n") + steam + "\n" + cube + "\n" + wegame;
    }
}

std::string PlatformId(GamePlatform platform) {
    switch (platform) {
    case GamePlatform::steam: return "steam";
    case GamePlatform::cube: return "cube";
    case GamePlatform::wegame: return "wegame";
    default: return "manual";
    }
}

GamePlatform InstalledPlatform(const fs::path& directory) {
    if (directory.empty()) return GamePlatform::manual;
    const auto marker = directory / kSetupPlatformFile;
    std::error_code ec;
    const auto status = fs::symlink_status(marker, ec);
    if (status.type() != fs::file_type::not_found) {
        if (!fs::is_regular_file(status)) return GamePlatform::manual;
        const auto id = ReadMetadata(marker);
        for (auto platform : {GamePlatform::steam, GamePlatform::cube, GamePlatform::wegame}) {
            if (id == PlatformId(platform)) return platform;
        }
        return GamePlatform::manual;
    }
    for (const auto& game : DetectGames()) {
        if (fs::equivalent(directory, game.directory, ec)) return game.platform;
    }
    return GamePlatform::manual;
}

namespace {
PlatformRoots RegisteredRoots() {
    PlatformRoots roots;
    for (auto hive : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        ReadPlatformRoots(hive, KEY_WOW64_32KEY, roots);
        ReadPlatformRoots(hive, KEY_WOW64_64KEY, roots);
    }
    return roots;
}
}  // namespace

std::vector<GameLocation> DetectGames() {
    return DetectGamesFromRoots(RegisteredRoots());
}

bool CanLaunchViaSteam(const fs::path& directory, const fs::path& steam, const PlatformRoots& roots) {
    std::error_code ec;
    if (directory.empty() || !steam.is_absolute() || _wcsicmp(steam.filename().c_str(), L"steam.exe") ||
        !fs::is_regular_file(steam, ec) || !fs::is_regular_file(directory / L"launch.exe", ec)) return false;

    // A setup marker can veto Steam, but can never authorize a copied installation.
    const auto marker = directory / kSetupPlatformFile;
    const auto status = fs::symlink_status(marker, ec);
    if (status.type() != fs::file_type::not_found &&
        (!fs::is_regular_file(status) || ReadMetadata(marker) != "steam")) return false;

    // Only associate playtime with one unambiguous Steam library
    // and check other platforms separately before discovery deduplicates paths.
    const auto games = DetectGamesFromRoots({{steam.parent_path()}, {}, {}});
    if (games.size() != 1 || !fs::equivalent(directory, games.front().directory, ec)) return false;
    for (const auto& other : DetectGamesFromRoots({{}, roots.cube_clients, roots.wegame_installs})) {
        if (fs::equivalent(directory, other.directory, ec) || ec) return false;
    }
    return true;
}

fs::path SteamClientForGame(const fs::path& directory) {
    fs::path steam = RegistryString(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamExe");
    if (steam.empty() || !CanLaunchViaSteam(directory, steam, RegisteredRoots())) return {};
    return steam.make_preferred();
}

std::vector<GameLocation> DetectGamesFromRoots(const PlatformRoots& roots) {
    std::vector<GameLocation> games;
    const auto add = [&](GamePlatform platform, fs::path directory) {
        std::error_code ec;
        if (directory.empty() || !fs::is_directory(directory / L"gamedata", ec)) return;
        directory = fs::absolute(directory, ec).lexically_normal();
        if (ec) return;
        const auto match = std::find_if(games.begin(), games.end(), [&](const GameLocation& other) {
            return fs::equivalent(directory, other.directory, ec);
        });
        if (match == games.end()) games.push_back({platform, directory});
    };
    auto libraries = roots.steam_clients;
    for (const auto& client : roots.steam_clients) {
        ReadValvePairs(client / L"steamapps/libraryfolders.vdf", [&](const std::string& key, const std::string& value) {
            if (key == "path" || key.find_first_not_of("0123456789") == key.npos)
                AddRoot(libraries, Decode(value, CP_UTF8));
        });
    }
    for (const auto& library : libraries) add(GamePlatform::steam, SteamGame(library));
    for (const auto& client : roots.cube_clients) add(GamePlatform::cube, CubeGame(client));
    for (const auto& install : roots.wegame_installs) add(GamePlatform::wegame, install);
    return games;
}

std::string CpkStatusName(CpkStatus status) {
    switch (status) {
    case CpkStatus::original: return "原版";
    case CpkStatus::modified: return "已修改";
    case CpkStatus::missing: return "缺失";
    case CpkStatus::extra: return "额外文件";
    default: return "读取失败";
    }
}

std::string GameEdition(GamePlatform platform, const std::vector<CpkResult>& rows) {
    if (platform == GamePlatform::manual || rows.empty()) return "未知";
    bool original = true;
    for (const auto& package : kOriginals) {
        const auto row = std::find_if(rows.begin(), rows.end(), [&](const auto& result) {
            return !_stricmp(result.name.c_str(), package.name);
        });
        if (row == rows.end()) return "未知";  // Incomplete scan, not an observed missing file.
        if (row->status != CpkStatus::original) original = false;
    }
    const auto name = platform == GamePlatform::cube ? "方块" : PlatformName(platform);
    return (original ? "原版 (" : "修改版 (") + name + ")";
}

std::string CpkWarnings(const std::vector<CpkResult>& rows) {
    std::string warning;
    for (const auto& row : rows) {
        if (row.status == CpkStatus::original || row.status == CpkStatus::extra) continue;
        if (!warning.empty()) warning += "、";
        warning += row.name + "（" + CpkStatusName(row.status) + "）";
    }
    return warning;
}

std::vector<CpkResult> CheckGameCpks(const fs::path& directory, const CpkProgress& progress) {
    const auto data = directory / L"gamedata";
    std::vector<std::string> extras;
    std::error_code ec;
    for (fs::directory_iterator it(data, ec), end; !ec && it != end; it.increment(ec)) {
        const auto file = it->path().filename();
        if (_wcsicmp(file.extension().c_str(), L".cpk") != 0 || it->is_directory(ec)) continue;
        const auto utf8 = file.u8string();
        std::string name(utf8.begin(), utf8.end());
        if (std::none_of(std::begin(kOriginals), std::end(kOriginals), [&](const auto& original) {
            return !_stricmp(name.c_str(), original.name);
        })) extras.push_back(std::move(name));
    }
    std::sort(extras.begin(), extras.end());
    std::vector<CpkResult> results;
    const auto total = std::size(kOriginals) + extras.size();
    results.reserve(total);
    const auto report = [&](CpkResult result) {
        results.push_back(std::move(result));
        if (progress) progress(results.size(), total, results.back());
    };
    const auto inspect = [&](std::string name, std::string expected) {
        const auto path = data / Decode(name, CP_UTF8);
        CpkResult item{std::move(name), CpkStatus::unreadable, std::move(expected), {}};
        const auto status = fs::status(path, ec);
        if (status.type() == fs::file_type::not_found && !item.expected_sha256.empty()) {
            item.status = CpkStatus::missing;
        } else if (fs::is_regular_file(status)) {
            try {
                item.actual_sha256 = update::Sha256(path);
                if (item.expected_sha256.empty()) item.status = CpkStatus::extra;
                else item.status = item.actual_sha256 == item.expected_sha256 ? CpkStatus::original : CpkStatus::modified;
            } catch (const std::exception&) {
                // Keep the read error local; every other package still needs checking.
            }
        }
        report(std::move(item));
    };
    for (const auto& original : kOriginals) inspect(original.name, original.hash);
    for (auto& name : extras) inspect(std::move(name), {});
    return results;
}

}  // namespace pal4::inject::launcher
