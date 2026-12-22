#include "../src/launcher/game_detection.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string_view>
#include <windows.h>

namespace {
namespace fs = std::filesystem;
using namespace pal4::inject::launcher;

void Check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Fixture {
    fs::path root = fs::temp_directory_path() / (L"pal4-detection-" + std::to_wstring(GetCurrentProcessId()));
    Fixture() { Check(fs::create_directory(root), "cannot create private fixture directory"); }
    ~Fixture() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};

void Write(const fs::path& path, std::string_view text) {
    fs::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output << text;
    Check(output.good(), "fixture write failed");
}

void TestDiscovery() {
    Fixture f;
    const auto client = f.root / L"Steam";
    const auto library = f.root / L"其他库";
    const auto game = library / L"steamapps/common/Custom PAL4";
    const auto cube = f.root / L"Cube/games/apps";
    const auto wegame = f.root / L"WeGame";
    fs::create_directories(game / L"gamedata");
    fs::create_directories(cube / L"1000001/gamedata");
    fs::create_directories(wegame / L"gamedata");
    std::string escaped;
    for (const auto c : library.u8string()) {
        if (c == '\\') escaped += '\\';
        escaped += static_cast<char>(c);
    }
    const auto vdf = client / L"steamapps/libraryfolders.vdf";
    const auto acf = library / L"steamapps/appmanifest_681820.acf";
    const auto manifest = cube / L"app_1000001.manifest";
    Write(vdf, "\"libraryfolders\" { \"1\" { \"path\" \"" + escaped + "\" } }");
    Write(acf, R"("AppState" { "appid" "681820" "installdir" "Custom PAL4" })");
    Write(manifest, "{\"appid\":1000001,\"name\":\"\xcf\xc9\xbd\xa3\"}");
    const PlatformRoots roots{{client}, {f.root / L"Cube"}, {wegame, wegame / L".", f.root / L"stale", client}};
    const auto detected = DetectGamesFromRoots(roots);
    Check(detected.size() == 3 && detected[0].platform == GamePlatform::steam &&
          detected[1].platform == GamePlatform::cube && detected[2].platform == GamePlatform::wegame,
          "Steam library, GBK Cube manifest, WeGame or stale/duplicate handling failed");
    Check(DetectGamesFromRoots({}).empty(), "discovery added a manual location");
    Write(wegame / L"rail_api.dll", "marker");
    Write(wegame / L"2000153_user_id.id", "marker");
    Check(InstalledPlatform(wegame) == GamePlatform::manual, "guessed platform from unregistered DLLs");
    Check(InstalledPlatform(game) == GamePlatform::manual, "guessed platform from unregistered Steam manifest");
    Write(vdf, "\"LibraryFolders\" { \"1\" \"" + escaped + "\" }");
    Check(DetectGamesFromRoots(roots).size() == 3, "legacy Steam library syntax not recognized");
    Write(acf, R"("AppState" { "appid" "9999" "installdir" "Custom PAL4" })");
    Write(manifest, R"({"appid":1000002})");
    Check(DetectGamesFromRoots(roots).size() == 1, "unrelated manifest or stale selection accepted");
}

void TestSteamLaunchGuard() {
    Fixture f;
    const auto client = f.root / L"Steam";
    const auto library = f.root / L"其他库";
    const auto game = library / L"steamapps/common/Custom PAL4";
    const auto cube = f.root / L"Cube/games/apps";
    const auto wegame = f.root / L"WeGame";
    fs::create_directories(game / L"gamedata");
    fs::create_directories(cube / L"1000001/gamedata");
    fs::create_directories(wegame / L"gamedata");
    std::string escaped;
    for (const auto c : library.u8string()) {
        if (c == '\\') escaped += '\\';
        escaped += static_cast<char>(c);
    }
    const auto vdf = client / L"steamapps/libraryfolders.vdf";
    const auto acf = library / L"steamapps/appmanifest_681820.acf";
    const auto manifest = cube / L"app_1000001.manifest";
    Write(vdf, "\"libraryfolders\" { \"1\" { \"path\" \"" + escaped + "\" } }");
    Write(acf, R"("AppState" { "appid" "681820" "installdir" "Custom PAL4" })");
    Write(manifest, "{\"appid\":1000001,\"name\":\"\xcf\xc9\xbd\xa3\"}");
    const PlatformRoots roots{{client}, {f.root / L"Cube"}, {wegame, wegame / L".", f.root / L"stale", client}};
    const auto steam = client / L"steam.exe";
    Write(steam, "client");
    Check(!CanLaunchViaSteam(game, steam, roots), "missing launch.exe accepted");
    Write(game / L"launch.exe", "game");
    Check(CanLaunchViaSteam(game, steam, roots), "registered legacy Steam installation rejected");
    for (const auto& other : {wegame, cube / L"1000001", f.root / L"copy"}) {
        Write(other / L"launch.exe", "game");
        Write(other / kSetupPlatformFile, "steam");
        Write(other / L"mods/display.ini", "[display]\nborderless=0\nmonitor=\nsteam=1\n");
        Check(!CanLaunchViaSteam(other, steam, roots), "copied Steam configuration authorized another game");
    }
    for (const auto* marker : {"cube", "wegame", "manual", "unknown", ""}) {
        Write(game / kSetupPlatformFile, marker);
        Check(!CanLaunchViaSteam(game, steam, roots), "conflicting platform marker accepted");
    }
    Write(game / kSetupPlatformFile, "steam");
    Check(CanLaunchViaSteam(game, steam, roots), "registered Steam game with marker rejected");
    auto conflict = roots;
    conflict.wegame_installs.push_back(game);
    Check(!CanLaunchViaSteam(game, steam, conflict), "overlapping WeGame path accepted");
    Write(client / L"steamapps/appmanifest_681820.acf", R"("appid" "681820" "installdir" "duplicate")");
    fs::create_directories(client / L"steamapps/common/duplicate/gamedata");
    Check(!CanLaunchViaSteam(game, steam, roots), "ambiguous Steam libraries accepted");
    fs::remove(client / L"steamapps/appmanifest_681820.acf");
    Write(f.root / L"second/steam.exe", "client");
    Check(!CanLaunchViaSteam(game, f.root / L"second/steam.exe", roots), "wrong Steam client accepted");
    Check(!CanLaunchViaSteam(game, {}, roots), "missing Steam client accepted");
    Write(acf, R"("AppState" { "appid" "9999" "installdir" "Custom PAL4" })");
    Check(!CanLaunchViaSteam(game, steam, roots), "changed Steam AppID accepted");
}

void TestPlatformMarker() {
    const auto steam = CpkRepairAdvice(GamePlatform::steam);
    const auto cube = CpkRepairAdvice(GamePlatform::cube);
    const auto wegame = CpkRepairAdvice(GamePlatform::wegame);
    const auto manual = CpkRepairAdvice(GamePlatform::manual);
    Check(steam.find("属性 > 已安装文件 > 验证游戏文件的完整性") != std::string::npos &&
          cube.find("右下角「修复文件」") != std::string::npos &&
          wegame.find("游戏修复") != std::string::npos && wegame.find("备份存档") != std::string::npos,
          "missing platform repair steps");
    Check(manual.find("原购买平台") != std::string::npos && manual.find(steam) != std::string::npos &&
          manual.find(cube) != std::string::npos && manual.find(wegame) != std::string::npos,
          "manual selection should list all repair paths");
    Fixture f;
    const auto marker = f.root / kSetupPlatformFile;
    Check(PlatformId(GamePlatform::steam) == "steam" && PlatformId(GamePlatform::cube) == "cube" &&
          PlatformId(GamePlatform::wegame) == "wegame" && PlatformId(GamePlatform::manual) == "manual",
          "unexpected setup platform encoding");
    for (auto platform : {GamePlatform::steam, GamePlatform::cube, GamePlatform::wegame, GamePlatform::manual}) {
        Write(marker, PlatformId(platform));
        Check(InstalledPlatform(f.root) == platform, "platform marker did not round-trip");
    }
    for (const auto* invalid : {"", "Steam", "steam\n", "wegame ", "unknown"}) {
        Write(marker, invalid);
        Check(InstalledPlatform(f.root) == GamePlatform::manual, "malformed marker treated as platform");
    }
}

void TestResources() {
    Fixture f;
    const auto data = f.root / L"gamedata";
    fs::create_directories(data / L"2d.cpk");
    Write(data / L"UI.CPK", "abc");
    Write(data / L"额外.CPK", "custom");
    Write(data / L"locked.cpk", "locked");
    struct LockedFile {
        HANDLE handle;
        ~LockedFile() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    } lock{CreateFileW((data / L"locked.cpk").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr)};
    Check(lock.handle != INVALID_HANDLE_VALUE, "cannot lock extra CPK");
    Write(data / L"backup.cpk.bak", "ignore");
    std::size_t calls = 0;
    const auto rows = CheckGameCpks(f.root, [&](std::size_t done, std::size_t total, const CpkResult& item) {
        Check(++calls == done && total == 14 && !item.name.empty(), "wrong progress notification");
    });
    Check(calls == 14 && rows.size() == calls, "did not report all CPKs");
    Check(GameEdition(GamePlatform::steam, {}) == "未知" && GameEdition(GamePlatform::manual, rows) == "未知",
          "missing scan or manual install classified as known");
    Check(GameEdition(GamePlatform::cube, rows) == "修改版 (方块)", "modified edition not identified");
    auto clean = rows;
    for (auto& row : clean) {
        if (!row.expected_sha256.empty()) row.status = CpkStatus::original;
    }
    Check(GameEdition(GamePlatform::steam, clean) == "原版 (Steam)" &&
          GameEdition(GamePlatform::wegame, clean) == "原版 (WeGame)" &&
          GameEdition(GamePlatform::manual, clean) == "未知", "extra files influenced edition");
    for (auto status : {CpkStatus::missing, CpkStatus::modified, CpkStatus::unreadable}) {
        clean.front().status = status;
        Check(GameEdition(GamePlatform::steam, clean) == "修改版 (Steam)", "standard package failure ignored");
    }
    const auto warnings = CpkWarnings(rows);
    Check(warnings.find("ui.cpk（已修改）") != std::string::npos &&
          warnings.find("script.cpk（缺失）") != std::string::npos &&
          warnings.find("locked.cpk（读取失败）") != std::string::npos &&
          warnings.find("额外.CPK") == std::string::npos, "incorrect game page warning");
    std::set<std::string> names;
    for (const auto& row : rows) {
        Check(names.insert(row.name).second, "duplicate CPK");
        if (row.name == "2d.cpk") Check(row.status == CpkStatus::unreadable, "invalid CPK was not diagnosed");
        else if (row.name == "ui.cpk") {
            Check(row.status == CpkStatus::modified &&
                  row.actual_sha256 == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
                  "modified CPK hash not reported");
        } else if (row.name == "额外.CPK") {
            Check(row.status == CpkStatus::extra && row.expected_sha256.empty() &&
                  row.actual_sha256 == "6cdfd271da635d491e37a2b4a1044b306e6e9e039aeadee95bb355efadf8cb33",
                  "extra CPK hash not reported");
        } else if (row.name == "locked.cpk") {
            Check(row.status == CpkStatus::unreadable && row.actual_sha256.empty() && row.expected_sha256.empty(),
                  "unreadable extra CPK not reported");
        } else Check(row.status == CpkStatus::missing, "absent CPK misclassified");
    }
    Check(names.contains("2d.cpk") && names.contains("ui.cpk") && names.contains("额外.CPK") &&
          names.contains("locked.cpk"), "unexpected filenames");
}

void TestInstalled() {
    std::set<GamePlatform> verified;
    for (const auto& game : DetectGames()) {
        if (!fs::exists(game.directory / kSetupPlatformFile)) {
            Check(InstalledPlatform(game.directory / L".") == game.platform, "legacy directory equivalence failed");
        }
        const auto results = CheckGameCpks(game.directory);
        const auto originals = std::count_if(results.begin(), results.end(), [](const auto& row) {
            return row.status == CpkStatus::original;
        });
        std::cout << PlatformName(game.platform) << ": " << originals << "/12 original\n";
        Check(originals == 12, "installed resources differ from baseline");
        verified.insert(game.platform);
    }
    Check(verified.size() == 3, "not all three platforms detected");
}
}  // namespace

int main(int argc, char** argv) {
    try {
        TestDiscovery();
        TestSteamLaunchGuard();
        TestPlatformMarker();
        TestResources();
        if (argc == 2 && std::string_view(argv[1]) == "--installed") TestInstalled();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
