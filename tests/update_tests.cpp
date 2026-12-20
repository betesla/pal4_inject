#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <fstream>
#include <iostream>
#include <functional>
#include <crtdbg.h>
#include "update_installer.h"
#include "update_client.h"
#include "transfer_control.h"
#include <algorithm>
#include <chrono>
#include <map>
#include <atomic>
#include <thread>
#include <shellapi.h>
#include "nlohmann/json.hpp"
using namespace pal4::inject::update;
namespace launcher = pal4::inject::launcher;
namespace fs = std::filesystem;
using Json = nlohmann::json;
fs::path child_log;
void Write(const fs::path& p, const std::string& s) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << s; }
std::string Read(const fs::path& p) { std::ifstream in(p, std::ios::binary); return {std::istreambuf_iterator<char>(in), {}}; }
void Reject(const std::function<void()>& fn) { bool rejected=false; try { fn(); } catch(const std::exception&) { rejected=true; } assert(rejected); }
PROCESS_INFORMATION Spawn(const fs::path& exe, const std::vector<std::wstring>& args, const fs::path& cwd) {
    auto cmd=QuoteArgument(exe.wstring()); for(const auto& arg:args) cmd+=L" "+QuoteArgument(arg);
    STARTUPINFOW si{}; si.cb=sizeof(si); PROCESS_INFORMATION pi{};
    child_log = cwd / "test-child.log";
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    auto log = CreateFileW(child_log.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &security, CREATE_ALWAYS, 0, nullptr);
    assert(log != INVALID_HANDLE_VALUE);
    si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = si.hStdError = log;
    assert(CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,cwd.c_str(),&si,&pi));
    CloseHandle(log); return pi;
}
DWORD Finish(PROCESS_INFORMATION pi) {
    assert(WaitForSingleObject(pi.hProcess,30000)==WAIT_OBJECT_0); DWORD code=0;
    assert(GetExitCodeProcess(pi.hProcess,&code)); CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    if (code) std::cerr << Read(child_log); return code;
}
struct Fixture {
    fs::path root,stage; Manifest manifest;
    Fixture() {
        root=CreateStage(fs::temp_directory_path())/L"中文 game space"; fs::create_directories(root); stage=CreateStage(root);
        manifest.version="9.0.0"; manifest.package_name="PAL4Plus_v9.0.0_win32.zip";
        manifest.package_size=1; manifest.package_sha256=std::string(64,'a');
        for(const std::string p:{"PAL4.exe","PAL4Plus.exe","pal4_inject/runtime.dll","pal4_inject/cli.exe"}) {
            Write(root/p,"old "+p); Write(stage/"payload"/p,"new "+p);
        }
        Write(root/"save/slot.sav","my save"); Write(root/"config.cfg","my display settings");
        Write(root/"pal4_inject/inject_settings.ini","my controller settings"); Refresh();
    }
    void Refresh() {
        manifest.files.clear();
        for(const std::string p:{"PAL4.exe","PAL4Plus.exe","pal4_inject/runtime.dll","pal4_inject/cli.exe"}) {
            const auto payload=stage/"payload"/p; manifest.files.push_back({p,fs::file_size(payload),Sha256(payload)});
        }
        Write(stage/"manifest.json",FormatManifest(manifest));
    }
    void UserData() {
        assert(Read(root/"save/slot.sav")=="my save"); assert(Read(root/"config.cfg")=="my display settings");
        assert(Read(root/"pal4_inject/inject_settings.ini")=="my controller settings");
    }
    ~Fixture() { std::error_code ignored; fs::remove_all(root.parent_path(),ignored); }
};
void Parsing() {
    assert(IsNewerVersion("v0.2.10","v0.2.9")); assert(IsNewerVersion("1.0.0","0.99.99"));
    assert(!IsNewerVersion("v0.2.2","0.2.2")); assert(!IsNewerVersion("0.2.1","0.2.2"));
    Version v{};
    for(const auto* s:{"","1.2","1.2.3.4","v01.2.3","1.2.-1","1.2.3-beta","1.2.3+build","4294967296.0.0"," 1.2.3"}) assert(!ParseVersion(s,&v));
    assert(!IsNewerVersion("1.0.0","invalid")); Fixture f;
    const auto original=FormatManifest(f.manifest); assert(ParseManifest(original).files.size()==4);
    const auto invalid=[&](const auto& mutate) { auto j=Json::parse(original); mutate(j); Reject([&]{ParseManifest(j.dump());}); };
    invalid([](auto& j){j["platform"]="win64";}); invalid([](auto& j){j["schema_version"]=2;});
    invalid([](auto& j){j["channel"]="beta";}); invalid([](auto& j){j["package"]["size"]=-1;});
    auto large = Json::parse(original);
    constexpr auto package_limit = 3072ULL * 1024 * 1024;
    large["package"]["size"] = package_limit;
    assert(ParseManifest(large.dump()).package_size == package_limit);
    invalid([](auto& j){j["package"]["size"]=package_limit + 1;});
    invalid([](auto& j){j["package"]["sha256"]="bad";});
    invalid([](auto& j){j["package"]["name"]="PAL4Plus_v8.0.0_win32.zip";});
    invalid([](auto& j){j["files"].push_back(j["files"][0]);}); invalid([](auto& j){j["files"].erase(0);});
    invalid([](auto& j){j["remove"]=Json::array({"PAL4.exe"});});
    for(const auto* p:{"../PAL4Plus.exe","C:/PAL4Plus.exe","launch.exe","save/a.sav","config.cfg","pal4_inject/inject_settings.ini","PAL4_inject/runtime.dll",
                       "mods/modhost.dll","mods/cli.exe","mods/proxy-owner","mods/THIRD_PARTY_NOTICES.txt"}) {
        invalid([&](auto& j){j["files"][0]["path"]=p;}); invalid([&](auto& j){j["remove"]=Json::array({p});});
    }
    invalid([](auto& j){j["remove"]=Json::array({"PAL4Plus.exe"});});
    auto gh=Json{{"tag_name","v9.0.0"},{"body","notes"},{"assets",Json::array({{{"name","update.json"},{"browser_download_url","https://example.com/update.json"}}})}};
    assert(ParseRelease(gh.dump()).manifest_url=="https://example.com/update.json");
    auto ge=gh; ge["assets"]={{"links",Json::array({{{"name","update.json"},{"url","https://gitee.com/file"}}})}};
    // Gitee's nested author URL must never be mistaken for a release asset.
    ge["author"]={{"html_url","https://gitee.com/betesla"}};
    assert(ParseRelease(ge.dump()).manifest_url=="https://gitee.com/file");
    gh["prerelease"]=true; Reject([&]{ParseRelease(gh.dump());}); gh["prerelease"]=false;
    gh["draft"]=true; Reject([&]{ParseRelease(gh.dump());}); gh["draft"]=false;
    gh["assets"][0]["browser_download_url"]="http://example.com/update.json"; assert(ParseRelease(gh.dump()).manifest_url.empty());
    assert(!IsHttpsUrl("https://user@host/file")); Write(f.root/"hash","abc");
    assert(Sha256(f.root/"hash")=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    Reject([&]{VerifyFile(f.root/"hash",3,std::string(64,'0'));});
    for(const std::wstring arg:{L"",L"中文 space",L"a\\\"b",L"C:\\space dir\\"}) {
        int argc=0; auto argv=CommandLineToArgvW((L"test.exe "+QuoteArgument(arg)).c_str(),&argc);
        assert(argv && argc==2 && argv[1]==arg); LocalFree(argv);
    }
    std::cout<<"Parsing, versions, SHA256 and quoting passed\n";
}
Manifest HostFixture(Fixture& f, const std::string& directory, const bool packaged_marker = false) {
    const auto payload = f.stage / "payload";
    for (const auto* path : {"PAL4.exe", "PAL4Plus.exe", "pal4_inject/runtime.dll", "pal4_inject/cli.exe"}) {
        fs::remove(payload / path);
    }
    f.manifest.schema_version = 2;
    f.manifest.package_name = "PAL4Plus_Host_v9.0.0_win32.zip";
    f.manifest.files.clear();
    for (const std::string& path : {std::string("d3d9.dll"), std::string("PAL4Mods.exe"),
                                    directory + "/modhost.dll", directory + "/cli.exe",
                                    directory + "/THIRD_PARTY_NOTICES.txt"}) {
        Write(payload / path, "host " + path);
        f.manifest.files.push_back({path, fs::file_size(payload / path), Sha256(payload / path)});
    }
    if (packaged_marker) {
        const auto marker = directory + "/proxy-owner";
        Write(payload / marker, Sha256(payload / "d3d9.dll") + "\n");
        f.manifest.files.push_back({marker, fs::file_size(payload / marker), Sha256(payload / marker)});
    }
    const auto text = FormatManifest(f.manifest);
    Write(f.stage / "manifest.json", text);
    return ParseManifest(text);
}

void HostTransactions() {
    for (const std::string directory : {"pal4_inject", "mods"}) {
        Fixture f;
        const bool current = directory == "mods";
        const auto manifest = HostFixture(f, directory, current);
        assert(LauncherFileName(manifest) == "PAL4Mods.exe");
        assert(HostProxyOwnerPath(manifest) == directory + "/proxy-owner");

        auto previous_preview = manifest;
        previous_preview.files[1].path = "PAL4Plus.exe";
        assert(LauncherFileName(ParseManifest(FormatManifest(previous_preview))) == "PAL4Plus.exe");
        auto invalid = manifest;
        invalid.files.push_back(previous_preview.files[1]);
        Reject([&] { ParseManifest(FormatManifest(invalid)); });
        for (const std::string path : {"PAL4.exe", "mods/preferences.json",
                                      current ? "pal4_inject/proxy-owner" : "mods/proxy-owner",
                                      current ? "pal4_inject/THIRD_PARTY_NOTICES.txt" : "mods/THIRD_PARTY_NOTICES.txt"}) {
            invalid = manifest;
            invalid.files.push_back({path, 1, std::string(64, 'a')});
            Reject([&] { ParseManifest(FormatManifest(invalid)); });
        }
        invalid = manifest;
        invalid.files[3].path = current ? "pal4_inject/cli.exe" : "mods/cli.exe";
        Reject([&] { ParseManifest(FormatManifest(invalid)); });

        Write(f.root / "d3d9.dll", "foreign proxy");
        Reject([&] { InstallTransaction(f.root, f.stage, manifest); });
        assert(Read(f.root / "d3d9.dll") == "foreign proxy");

        const auto old_hash = Sha256(f.root / "d3d9.dll") + "\n";
        const auto legacy_owner = f.root / "pal4_inject/proxy-owner";
        const auto marker = f.root / directory / "proxy-owner";
        Write(legacy_owner, old_hash);
        if (current) {
            Write(marker, "invalid current ownership");
            Reject([&] { InstallTransaction(f.root, f.stage, manifest); });
            assert(Read(f.root / "d3d9.dll") == "foreign proxy");
            fs::remove(marker);
        }
        Write(f.root / "mods/user-settings.json", "user settings");
        InstallTransaction(f.root, f.stage, manifest);
        assert(Read(f.root / "d3d9.dll") == "host d3d9.dll");
        assert(Read(f.root / "PAL4Mods.exe") == "host PAL4Mods.exe");
        assert(Read(marker) == Sha256(f.root / "d3d9.dll") + "\n");
        assert(Read(f.root / "PAL4.exe") == "old PAL4.exe");
        RollbackTransaction(f.root, f.stage);
        assert(!fs::exists(f.root / "PAL4Mods.exe"));
        assert(Read(f.root / "d3d9.dll") == "foreign proxy");
        assert(Read(legacy_owner) == old_hash);
        if (current) assert(!fs::exists(marker));
        assert(Read(f.root / "mods/user-settings.json") == "user settings");
        f.UserData();
    }
    {
        Fixture f;
        const auto manifest = HostFixture(f, "mods");
        Write(f.root / "d3d9.dll", "existing mods proxy");
        const auto marker = f.root / "mods/proxy-owner";
        const auto old_hash = Sha256(f.root / "d3d9.dll") + "\n";
        Write(marker, old_hash);
        InstallTransaction(f.root, f.stage, manifest);
        assert(Read(marker) == Sha256(f.root / "d3d9.dll") + "\n");
        RollbackTransaction(f.root, f.stage);
        assert(Read(marker) == old_hash);
        assert(Read(f.root / "d3d9.dll") == "existing mods proxy");
    }
}

void Transactions() {
    {
        Fixture f;
        for (const std::string p : {"pal4_inject/openvr_api.dll", "pal4_inject/OPENVR_LICENSE.txt",
                                    "pal4_inject/vr_probe.exe"}) {
            Write(f.stage / "payload" / p, "VR payload " + p);
            f.manifest.files.push_back({p, fs::file_size(f.stage / "payload" / p),
                                        Sha256(f.stage / "payload" / p)});
        }
        const auto manifest = ParseManifest(FormatManifest(f.manifest));
        InstallTransaction(f.root, f.stage, manifest);
        assert(Read(f.root / "pal4_inject/openvr_api.dll") == "VR payload pal4_inject/openvr_api.dll");
        RollbackTransaction(f.root, f.stage);
        assert(!fs::exists(f.root / "pal4_inject/openvr_api.dll"));
        assert(!fs::exists(f.root / "pal4_inject/OPENVR_LICENSE.txt"));
        assert(!fs::exists(f.root / "pal4_inject/vr_probe.exe"));
        f.UserData();
    }
    {
        Fixture f; fs::remove(f.root/"pal4_inject/cli.exe"); Write(f.root/"PAL4_inject.exe","legacy");
        f.manifest.remove={"PAL4_inject.exe"}; InstallTransaction(f.root,f.stage,f.manifest);
        assert(Read(f.root/"PAL4.exe")=="new PAL4.exe");
        assert(Read(f.root/"pal4_inject/runtime.dll")=="new pal4_inject/runtime.dll"); assert(!fs::exists(f.root/"PAL4_inject.exe"));
        RollbackTransaction(f.root,f.stage); assert(Read(f.root/"PAL4Plus.exe")=="old PAL4Plus.exe");
        assert(Read(f.root/"PAL4.exe")=="old PAL4.exe");
        assert(Read(f.root/"PAL4_inject.exe")=="legacy"); assert(!fs::exists(f.root/"pal4_inject/cli.exe"));
        RollbackTransaction(f.root,f.stage); f.UserData();
    }
    {
        Fixture f; HANDLE locked=CreateFileW((f.root/"PAL4Plus.exe").c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        assert(locked!=INVALID_HANDLE_VALUE); Reject([&]{InstallTransaction(f.root,f.stage,f.manifest);}); CloseHandle(locked);
        assert(Read(f.root/"pal4_inject/runtime.dll")=="old pal4_inject/runtime.dll"); assert(Read(f.root/"PAL4Plus.exe")=="old PAL4Plus.exe");
        assert(Read(f.root/"PAL4.exe")=="old PAL4.exe");
        assert(!fs::exists(f.root/".pal4plus-update/pending.json")); f.UserData();
    }
    {
        Fixture f; Write(f.stage/"payload/pal4_inject/runtime.dll","corrupt"); Reject([&]{InstallTransaction(f.root,f.stage,f.manifest);});
        assert(Read(f.root/"PAL4Plus.exe")=="old PAL4Plus.exe");
    }
    {
        Fixture f; InstallTransaction(f.root,f.stage,f.manifest);
        const auto backup = f.stage / "backup/PAL4Plus.exe";
        const auto locked = CreateFileW(backup.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        assert(locked != INVALID_HANDLE_VALUE);
        CommitTransaction(f.root,f.stage); // cleanup failure must not undo a committed update
        assert(Read(f.root / "PAL4Plus.exe") == "new PAL4Plus.exe");
        CloseHandle(locked);
        Reject([&]{RollbackTransaction(f.root,f.stage);});
        assert(!RecoverInterruptedUpdate(f.root)); assert(!fs::exists(f.stage)); f.UserData();
    }
    {
        Fixture f;
        HANDLE locked=CreateFileW((f.root/"PAL4.exe").c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        assert(locked!=INVALID_HANDLE_VALUE);
        Reject([&]{InstallTransaction(f.root,f.stage,f.manifest);}); CloseHandle(locked);
        assert(Read(f.root/"PAL4.exe")=="old PAL4.exe");
        assert(Read(f.root/"PAL4Plus.exe")=="old PAL4Plus.exe"); f.UserData();
    }
    std::cout<<"Transactions, locked-file rollback and settings preservation passed\n";
}
void DownloadLifecycle(const fs::path& root, const fs::path& zip, const Manifest& manifest);
void Packages() {
    Fixture f; const auto output=f.root/"packages"; const auto script=f.root/"package-test.ps1";
    Write(f.stage/"payload/pal4_inject/openvr_api.dll", "test OpenVR loader");
    Write(f.stage/"payload/pal4_inject/OPENVR_LICENSE.txt", "test OpenVR license");
    Write(f.stage/"payload/pal4_inject/vr_probe.exe", "test VR probe");
    Write(script,"param($Source,$Output,$Module)\n$ErrorActionPreference='Stop'\n. $Module\nNew-UpdatePackage -Source $Source -Output $Output -Version v9.0.0 -Notes 'fixture'\n");
    wchar_t system[MAX_PATH]{}; GetSystemDirectoryW(system,MAX_PATH); const auto ps=fs::path(system)/"WindowsPowerShell/v1.0/powershell.exe";
    assert(Finish(Spawn(ps,{L"-NoProfile",L"-ExecutionPolicy",L"Bypass",L"-File",script.wstring(),(f.stage/"payload").wstring(),output.wstring(),
        (fs::path(PAL4_SOURCE_DIR)/"scripts/update-package.ps1").wstring()},f.root))==0);
    auto manifest=ParseManifest(Read(output/"update.json")); const auto stage=CreateStage(f.root);
    assert(manifest.package_name=="PAL4Plus_v9.0.0_win32.zip");
    DownloadLifecycle(f.root, output / manifest.package_name, manifest);
    fs::copy_file(output/manifest.package_name,stage/"package.zip");
    auto no_space = manifest;
    no_space.files.front().size = fs::space(stage).capacity;
    const auto previous_executable = Read(f.root/"PAL4.exe");
    Reject([&] { ExtractPackage(stage, no_space, [] { return false; }); });
    assert(!fs::exists(stage/"payload"));
    assert(Read(f.root/"PAL4.exe")==previous_executable);
    ExtractPackage(stage,manifest,[]{return false;});
    assert(Read(stage/"payload/PAL4.exe")=="new PAL4.exe");
    assert(Read(stage/"payload/pal4_inject/openvr_api.dll")=="test OpenVR loader");
    assert(Read(stage/"payload/pal4_inject/OPENVR_LICENSE.txt")=="test OpenVR license");
    assert(Read(stage/"payload/pal4_inject/vr_probe.exe")=="test VR probe");
    assert(Read(stage/"payload/PAL4Plus.exe")=="new PAL4Plus.exe"); Reject([&]{ExtractPackage(stage,manifest,[]{return false;});});
    fs::remove(f.stage/"payload/PAL4.exe");
    assert(Finish(Spawn(ps,{L"-NoProfile",L"-ExecutionPolicy",L"Bypass",L"-File",script.wstring(),(f.stage/"payload").wstring(),output.wstring(),
        (fs::path(PAL4_SOURCE_DIR)/"scripts/update-package.ps1").wstring()},f.root))!=0);
    Write(f.stage/"payload/PAL4.exe","new PAL4.exe");
    Write(script,"param($Zip,$Entry)\n$ErrorActionPreference='Stop'\nAdd-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem\n$a=[IO.Compression.ZipFile]::Open($Zip,[IO.Compression.ZipArchiveMode]::Update)\ntry { $a.CreateEntry($Entry) | Out-Null } finally { $a.Dispose() }\n");
    for(const auto* entry:{L"../escaped.txt",L"PAL4Plus.exe",L"unlisted.txt"}) {
        const auto bad=CreateStage(f.root); fs::copy_file(output/manifest.package_name,bad/"package.zip");
        assert(Finish(Spawn(ps,{L"-NoProfile",L"-ExecutionPolicy",L"Bypass",L"-File",script.wstring(),(bad/"package.zip").wstring(),entry},f.root))==0);
        auto modified=manifest; modified.package_size=fs::file_size(bad/"package.zip"); modified.package_sha256=Sha256(bad/"package.zip");
        Reject([&]{ExtractPackage(bad,modified,[]{return false;});}); assert(!fs::exists(bad/"escaped.txt"));
    }
    std::cout<<"Release ZIP, extraction, traversal/duplicate/unlisted rejection passed\n";
}
void ArchiveFixture(const fs::path& root, const fs::path& payload, const fs::path& zip, Manifest& manifest) {
    const auto script = root / "single-host-test.ps1";
    Write(script, "param($Source,$Zip)\n$ErrorActionPreference='Stop'\n"
        "Add-Type -AssemblyName System.IO.Compression,System.IO.Compression.FileSystem\n"
        "$archive = [IO.Compression.ZipFile]::Open($Zip,[IO.Compression.ZipArchiveMode]::Create)\n"
        "try {\n"
        "  Get-ChildItem -LiteralPath $Source -File -Recurse | ForEach-Object {\n"
        "    $name = $_.FullName.Substring($Source.Length+1).Replace('\\','/')\n"
        "    [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive,$_.FullName,$name) | Out-Null\n"
        "  }\n"
        "} finally { $archive.Dispose() }\n");
    wchar_t system[MAX_PATH]{};
    GetSystemDirectoryW(system, MAX_PATH);
    const auto powershell = fs::path(system) / "WindowsPowerShell/v1.0/powershell.exe";
    assert(Finish(Spawn(powershell, {L"-NoProfile", L"-ExecutionPolicy", L"Bypass", L"-File",
        script.wstring(), payload.wstring(), zip.wstring()}, root)) == 0);
    manifest.package_size = fs::file_size(zip);
    manifest.package_sha256 = Sha256(zip);
}

void SingleHostPackage() {
    Fixture f;
    auto manifest = HostFixture(f, "mods", true);
    const auto package_contents = f.stage / "payload";
    const auto bundled_game = package_contents / "PAL4.exe";
    Write(bundled_game, "installation-only PAL4.exe");
    manifest.schema_version = 3;
    manifest.game_exe = File{"PAL4.exe", fs::file_size(bundled_game), Sha256(bundled_game)};

    const auto update_stage = CreateStage(f.root);
    const auto zip = update_stage / "package.zip";
    ArchiveFixture(f.root, package_contents, zip, manifest);
    manifest = ParseManifest(FormatManifest(manifest));
    auto editable = Json::parse(FormatManifest(manifest));
    editable["files"].push_back({{"path", "PAL4.exe"},
        {"size", manifest.game_exe->size}, {"sha256", manifest.game_exe->sha256}});
    Reject([&] { ParseManifest(editable.dump()); });

    const auto corrupt_stage = CreateStage(f.root);
    fs::copy_file(zip, corrupt_stage / "package.zip");
    auto corrupt = manifest;
    corrupt.game_exe->sha256 = std::string(64, '0');
    Reject([&] { ExtractPackage(corrupt_stage, corrupt, [] { return false; }); });
    assert(!fs::exists(corrupt_stage / "payload/PAL4.exe"));

    ExtractPackage(update_stage, manifest, [] { return false; });
    assert(!fs::exists(update_stage / "payload/PAL4.exe"));
    InstallTransaction(f.root, update_stage, manifest);
    assert(Read(f.root / "PAL4Mods.exe") == "host PAL4Mods.exe");
    assert(Read(f.root / "PAL4.exe") == "old PAL4.exe");
    f.UserData();
    std::cout << "Single installer ZIP updates host without extracting or replacing PAL4.exe\n";
}

void HostAssetPackage() {
    Fixture f;
    auto manifest = HostFixture(f, "mods", true);
    const auto payload = f.stage / "payload";
    const std::string existing = "mods/host-assets/data/current.txt";
    const std::string added = "mods/host-assets/data/next.txt";
    Write(f.root / existing, "previous resource");
    Write(f.root / "mods/packages/preserved.txt", "user package");
    Write(payload / existing, "new resource");
    Write(payload / added, "");
    for (const auto& path : {existing, added}) {
        manifest.files.push_back({path, fs::file_size(payload / path), Sha256(payload / path)});
    }
    Reject([&] { ParseManifest(FormatManifest(manifest)); }); // Managed extensions require schema 3.
    manifest.schema_version = 3;
    for (const auto* bad : {"mods/packages/overwrite.txt", "mods/host-assets/data/../bad",
                           "mods/host-assets/CON.txt", "mods/host-assets/data/next.txt.pal4plus-new",
                           "mods/host-assets/data/NEXT.TXT", "mods/host-assets/DATA/other.txt",
                           "mods/host-assets/data", "mods/host-assets/data/next.txt/child.txt"}) {
        auto invalid = manifest;
        invalid.files.push_back({bad, 1, std::string(64, 'a')});
        Reject([&] { ParseManifest(FormatManifest(invalid)); });
    }

    const auto stage = CreateStage(f.root);
    ArchiveFixture(f.root, payload, stage / "package.zip", manifest);
    manifest = ParseManifest(FormatManifest(manifest));
    assert(!manifest.game_exe);
    ExtractPackage(stage, manifest, [] { return false; });
    assert(!fs::exists(stage / "payload/PAL4.exe"));
    InstallTransaction(f.root, stage, manifest);
    assert(Read(f.root / existing) == "new resource");
    assert(fs::is_regular_file(f.root / added) && fs::file_size(f.root / added) == 0);

    assert(Read(f.root / "PAL4.exe") == "old PAL4.exe");
    assert(Read(f.root / "mods/packages/preserved.txt") == "user package");
    f.UserData();
    RollbackTransaction(f.root, stage);
    assert(Read(f.root / existing) == "previous resource");
    assert(!fs::exists(f.root / added));
    assert(Read(f.root / "mods/packages/preserved.txt") == "user package");
    f.UserData();
    std::cout << "Host asset ZIP adds, replaces and rolls back files without touching game or MOD state\n";
}
void Helpers() {
    RequireAvailableSpace(20, 20);
    try {
        RequireAvailableSpace(20, 19);
        throw std::logic_error("insufficient space was accepted");
    } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        if (message.find("20") == std::string::npos || message.find("19") == std::string::npos) throw;
    }
    Reject([&] { CheckUpdateSpace(fs::temp_directory_path(), UINT64_MAX); });
    const auto exe=ExecutablePath(); const auto fixture=exe.parent_path()/"pal4_update_fixture.exe";
    for(const bool fail:{false,true}) {
        Fixture f; fs::copy_file(fixture,f.root/"PAL4Plus.exe",fs::copy_options::overwrite_existing);
        fs::copy_file(fixture,f.stage/"payload/PAL4Plus.exe",fs::copy_options::overwrite_existing); f.Refresh();
        if(fail) Write(f.root/"fail-start","yes"); Write(f.stage/"job.json",Json{{"parent_pid",0}}.dump());
        assert(Finish(Spawn(exe,{L"--apply-update",(f.stage/"job.json").wstring()},f.root))==(fail?1UL:0UL));
        assert(Read(f.root/"pal4_inject/runtime.dll")==(fail?"old pal4_inject/runtime.dll":"new pal4_inject/runtime.dll"));
        assert(!fs::exists(f.root/".pal4plus-update/pending.json")); f.UserData();
    }
    for (const bool fail : {false, true}) {
        Fixture f;
        fs::remove(f.stage / "payload/PAL4.exe");
        fs::remove(f.stage / "payload/PAL4Plus.exe");
        fs::remove(f.stage / "payload/pal4_inject/runtime.dll");
        fs::copy_file(fixture, f.root / "PAL4Mods.exe");
        fs::copy_file(fixture, f.stage / "payload/PAL4Mods.exe");
        Write(f.stage / "payload/d3d9.dll", "proxy");
        Write(f.stage / "payload/pal4_inject/modhost.dll", "host");
        f.manifest.schema_version = 2;
        f.manifest.package_name = "PAL4Plus_Host_v9.0.0_win32.zip";
        f.manifest.files.clear();
        for (const std::string path : {"PAL4Mods.exe", "d3d9.dll", "pal4_inject/modhost.dll", "pal4_inject/cli.exe"}) {
            const auto payload = f.stage / "payload" / path;
            f.manifest.files.push_back({path, fs::file_size(payload), Sha256(payload)});
        }
        Write(f.stage / "manifest.json", FormatManifest(f.manifest));
        if (fail) Write(f.root / "fail-start", "yes");
        Write(f.stage / "job.json", Json{{"parent_pid", 0}, {"launcher", "PAL4Mods.exe"}}.dump());
        assert(Finish(Spawn(exe, {L"--apply-update", (f.stage / "job.json").wstring()}, f.root)) == (fail ? 1UL : 0UL));
        assert(fs::exists(f.root / "pal4_inject/modhost.dll") != fail);
        assert(!fs::exists(f.root / ".pal4plus-update/pending.json"));
        assert(Read(f.root / "PAL4Plus.exe") == "old PAL4Plus.exe");
        f.UserData();
    }
    {
        Fixture f; fs::copy_file(fixture,f.root/"PAL4Plus.exe",fs::copy_options::overwrite_existing);
        InstallTransaction(f.root,f.stage,f.manifest); Write(f.stage/"job.json",Json{{"parent_pid",0}}.dump());
        assert(Finish(Spawn(exe,{L"--apply-update",(f.stage/"job.json").wstring()},f.root))==0);
        assert(Sha256(f.root/"PAL4Plus.exe")==Sha256(fixture)); assert(Read(f.root/"pal4_inject/runtime.dll")=="old pal4_inject/runtime.dll"); f.UserData();
    }
    {
        Fixture f; fs::copy_file(fixture,f.root/"PAL4.exe",fs::copy_options::overwrite_existing); auto game=Spawn(f.root/"PAL4.exe",{L"--wait"},f.root);
        assert(IsGameRunning(f.root)); Reject([&]{InstallTransaction(f.root,f.stage,f.manifest);});
        assert(WaitForSingleObject(game.hProcess,0)==WAIT_TIMEOUT); TerminateProcess(game.hProcess,0); Finish(game);
        assert(!IsGameRunning(f.root));
    }
    std::cout<<"Helper readiness, failed-start rollback, interrupted recovery and game protection passed\n";
}
struct FakeTransport : Transport {
    std::map<std::string, std::string> pages;
    std::atomic_bool cancelled = false;
    std::atomic_int downloads = 0;
    void Cancel() override { cancelled = true; }
    void Reset() override { cancelled = false; }
    bool Cancelled() const override { return cancelled; }
    std::string Get(const std::string& url) override {
        if (!pages.contains(url)) throw std::runtime_error("offline");
        return pages.at(url);
    }
    void Download(const std::string&, const fs::path&, std::uint64_t,
        const std::function<void(std::uint64_t)>&) override {
        ++downloads;
        throw std::runtime_error("simulated disconnect");
    }
};
struct FileTransport final : FakeTransport {
    fs::path zip;
    explicit FileTransport(fs::path path) : zip(std::move(path)) {}
    void Download(const std::string&, const fs::path& target, std::uint64_t size,
        const std::function<void(std::uint64_t)>& progress) override {
        fs::copy_file(zip, target, fs::copy_options::overwrite_existing);
        progress(size);
    }
};
void DownloadLifecycle(const fs::path& root, const fs::path& zip, const Manifest& manifest) {
    auto transport = std::make_unique<FileTransport>(zip);
    transport->pages["https://gitee.com/api/v5/repos/betesla/pal4_inject/releases/latest"] =
        Json{{"tag_name", "v9.0.0"}, {"assets", Json::array({
            {{"name", "update.json"}, {"browser_download_url", "https://fixture.test/update.json"}},
            {{"name", manifest.package_name}, {"browser_download_url", "https://fixture.test/package.zip"}}
        })}}.dump();
    transport->pages["https://fixture.test/update.json"] = FormatManifest(manifest);
    const auto wait = [](Client& client, Phase phase) {
        const auto start = GetTickCount64();
        while (client.Snapshot().phase != phase) {
            assert(client.Snapshot().phase != Phase::failed);
            assert(GetTickCount64() - start < 10000);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    };
    fs::copy_file(ExecutablePath().parent_path() / "pal4_update_fixture.exe", root / "PAL4.exe", fs::copy_options::overwrite_existing);
    auto game = Spawn(root / "PAL4.exe", {L"--wait"}, root);
    fs::path prepared;
    {
        Client client(root, "0.2.2", std::move(transport));
        wait(client, Phase::available);
        client.Download(); wait(client, Phase::waiting_for_game);
        client.Cancel();
        assert(client.Snapshot().phase == Phase::available);
        assert(WaitForSingleObject(game.hProcess, 0) == WAIT_TIMEOUT);
        client.Download(); wait(client, Phase::waiting_for_game);
        TerminateProcess(game.hProcess, 0); Finish(game);
        wait(client, Phase::ready);
        prepared = client.TakeReadyStage();
        assert(!prepared.empty());
    }
    VerifyPayload(prepared, manifest); // ownership transferred; client destruction keeps it
    fs::remove_all(prepared);
    std::cout << "Download, cancel, game-exit wait and ready-stage transfer passed\n";
}
Status WaitClient(Client& client, bool download = false) {
    const auto start = GetTickCount64();
    for (;;) {
        const auto status = client.Snapshot();
        if ((!download && status.phase != Phase::checking) || (download && status.phase == Phase::failed)) return status;
        assert(GetTickCount64() - start < 3000);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}
void NetworkPolicy() {
    const std::string gitee = "https://gitee.com/api/v5/repos/betesla/pal4_inject/releases/latest";
    const std::string github = "https://api.github.com/repos/betesla/pal4_inject/releases/latest";
    Fixture f;
    const auto release = [&](const Manifest& manifest, const std::string& version, const std::string& origin) {
        return Json{{"tag_name", version}, {"assets", Json::array({
            {{"name", "update.json"}, {"browser_download_url", origin + "/update.json"}},
            {{"name", manifest.package_name}, {"browser_download_url", origin + "/package.zip"}}
        })}}.dump();
    };
    {
        auto transport = std::make_unique<FakeTransport>();
        Client client(f.root, "0.2.2", std::move(transport));
        assert(WaitClient(client).phase == Phase::idle);
    }
    {
        auto transport = std::make_unique<FakeTransport>();
        transport->pages[github] = release(f.manifest, "v9.0.0", "https://github.test");
        transport->pages["https://github.test/update.json"] = FormatManifest(f.manifest);
        Client client(f.root, "0.2.2", std::move(transport));
        assert(WaitClient(client).version == "9.0.0");
    }
    {
        auto transport = std::make_unique<FakeTransport>();
        transport->pages[gitee] = release(f.manifest, "v10.0.0", "https://gitee.test");
        transport->pages["https://gitee.test/update.json"] = FormatManifest(f.manifest);
        Client client(f.root, "0.2.2", std::move(transport));
        assert(WaitClient(client).phase == Phase::idle);
    }
    {
        auto transport = std::make_unique<FakeTransport>();
        transport->pages[gitee] = release(f.manifest, "v9.0.0", "https://gitee.test");
        transport->pages["https://gitee.test/update.json"] = FormatManifest(f.manifest);
        Client client(f.root, "10.0.0", std::move(transport));
        assert(WaitClient(client).phase == Phase::idle);
    }
    {
        auto transport = std::make_unique<FakeTransport>();
        transport->pages[gitee] = release(f.manifest, "v9.0.0", "https://gitee.test");
        transport->pages["https://gitee.test/update.json"] = FormatManifest(f.manifest);
        Fixture host_fixture;
        auto host = HostFixture(host_fixture, "mods", true);
        host.schema_version = 3;
        host.version = "8.0.0";
        host.package_name = "PAL4Plus_Host_v8.0.0_win32.zip";
        host.game_exe = File{"PAL4.exe", fs::file_size(f.root / "PAL4.exe"), Sha256(f.root / "PAL4.exe")};
        transport->pages[github] = release(host, "v8.0.0", "https://github.test");
        transport->pages["https://github.test/update.json"] = FormatManifest(host);

        Client client(f.root, "0.3.9", std::move(transport));
        const auto status = WaitClient(client);
        assert(status.phase == Phase::available && status.version == "8.0.0");
    }
    {
        auto transport = std::make_unique<FakeTransport>();
        auto* mock = transport.get();
        transport->pages[gitee] = release(f.manifest, "v9.0.0", "https://gitee.test");
        transport->pages[github] = release(f.manifest, "v9.0.0", "https://github.test");
        transport->pages["https://gitee.test/update.json"] = FormatManifest(f.manifest);
        transport->pages["https://github.test/update.json"] = FormatManifest(f.manifest);
        Client client(f.root, "0.2.2", std::move(transport));
        assert(WaitClient(client).phase == Phase::available);
        client.Download();
        assert(WaitClient(client, true).message == "simulated disconnect");
        assert(mock->downloads == 2);
        client.Download();
        assert(WaitClient(client, true).phase == Phase::failed);
        assert(mock->downloads == 4);
        f.UserData();
    }
    std::cout << "Offline network, tag mismatch, no downgrade, mirror fallback and retry passed\n";
}
struct ControlledInner final : Transport {
    std::string payload;
    std::atomic_bool cancelled{false};
    std::atomic_int downloads{0};
    std::atomic<std::uint64_t> written{0};

    void Cancel() override { cancelled = true; }
    void Reset() override { cancelled = false; }
    bool Cancelled() const override { return cancelled; }
    std::string Get(const std::string&) override {
        if (cancelled) throw std::runtime_error("interrupted");
        return "doc";
    }
    void Download(const std::string&, const fs::path& path, std::uint64_t size,
                  const std::function<void(std::uint64_t)>& progress) override {
        ++downloads;
        constexpr std::uint64_t kChunk = 16 * 1024;
        std::uint64_t offset = fs::exists(path) ? fs::file_size(path) : 0;
        std::ofstream output(path, std::ios::binary | (offset ? std::ios::app : std::ios::trunc));
        assert(output && offset <= size);
        if (offset) progress(offset);
        while (offset < size) {
            if (cancelled) throw std::runtime_error("interrupted");
            const auto count = (std::min)(kChunk, size - offset);
            output.write(payload.data() + offset, static_cast<std::streamsize>(count));
            output.flush();
            offset += count;
            written = offset;
            progress(offset);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
};

template<class Expected>
void CheckTransferFailure(const std::exception_ptr& failure, const char* label) {
    assert(failure);
    try {
        std::rethrow_exception(failure);
    } catch (const Expected&) {
        return;
    } catch (...) {
        std::cerr << label << ": unexpected exception type\n";
        assert(false);
    }
    assert(false);
}

void TransferPauseSkipCancel() {
    using launcher::TransferCancelled;
    using launcher::TransferControl;
    using launcher::TransferSkipped;
    const auto dir = CreateStage(fs::temp_directory_path());
    std::string payload(1024 * 1024, '\0');
    for (std::size_t i = 0; i < payload.size(); ++i) payload[i] = static_cast<char>(i * 7);
    constexpr std::uint64_t kChunk = 16 * 1024;
    const auto read = [](const fs::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), {});
    };
    {
        auto inner = std::make_unique<ControlledInner>();
        inner->payload = payload;
        auto* mock = inner.get();
        auto control = std::make_shared<TransferControl>(std::move(inner));
        const auto path = dir / L"paused.bin";
        std::exception_ptr failure;
        std::thread worker([&] {
            try {
                control->Download("https://example.invalid/mod.zip", path, payload.size(), [](std::uint64_t) {});
            } catch (...) {
                failure = std::current_exception();
            }
        });
        while (mock->written.load() < 4 * kChunk) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        control->Pause();
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        const auto parked = mock->written.load();
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        assert(control->Paused());
        assert(mock->written.load() == parked && parked < payload.size());
        control->Resume();
        worker.join();
        assert(!failure && !control->Paused());
        assert(read(path) == payload);
        assert(mock->downloads.load() >= 2);
        std::cout << "Pause interrupts and resumes from the bytes on disk passed\n";
    }
    {
        auto inner = std::make_unique<ControlledInner>();
        inner->payload = payload;
        auto* mock = inner.get();
        auto control = std::make_shared<TransferControl>(std::move(inner));
        const auto path = dir / L"cancelled.bin";
        std::exception_ptr failure;
        std::thread worker([&] {
            try {
                control->Download("https://example.invalid/mod.zip", path, payload.size(), [](std::uint64_t) {});
            } catch (...) {
                failure = std::current_exception();
            }
        });
        while (mock->written.load() < 4 * kChunk) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        control->Cancel();
        worker.join();
        CheckTransferFailure<TransferCancelled>(failure, "cancel");
        assert(control->Cancelling() && control->Cancelled());
        assert(!fs::exists(path) || fs::file_size(path) < payload.size());
    }
    {
        auto inner = std::make_unique<ControlledInner>();
        inner->payload = payload;
        auto* mock = inner.get();
        auto control = std::make_shared<TransferControl>(std::move(inner));
        const auto path = dir / L"skipped.bin";
        std::exception_ptr failure;
        std::thread worker([&] {
            try {
                control->Download("https://example.invalid/mod.zip", path, payload.size(), [](std::uint64_t) {});
            } catch (...) {
                failure = std::current_exception();
            }
        });
        while (mock->written.load() < 4 * kChunk) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        control->Skip();
        worker.join();
        CheckTransferFailure<TransferSkipped>(failure, "skip");
        // A skip applies to the current item only; the next item can proceed.
        control->Checkpoint();
        const auto next = dir / L"after-skip.bin";
        control->Download("https://example.invalid/next.zip", next, payload.size(), [](std::uint64_t) {});
        assert(read(next) == payload);
    }
    {
        auto inner = std::make_unique<ControlledInner>();
        inner->payload = payload;
        auto* mock = inner.get();
        auto control = std::make_shared<TransferControl>(std::move(inner));
        const auto path = dir / L"paused-then-skipped.bin";
        std::exception_ptr failure;
        std::thread worker([&] {
            try {
                control->Download("https://example.invalid/mod.zip", path, payload.size(), [](std::uint64_t) {});
            } catch (...) {
                failure = std::current_exception();
            }
        });
        while (mock->written.load() < 4 * kChunk) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        control->Pause();
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        control->Skip();
        worker.join();
        CheckTransferFailure<TransferSkipped>(failure, "skip while paused");
        assert(!control->Paused());
    }
    {
        auto control = std::make_shared<TransferControl>(std::make_unique<ControlledInner>());
        control->Pause();
        std::atomic_bool passed{false};
        std::thread worker([&] {
            control->Checkpoint();
            passed = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        assert(!passed);
        control->Resume();
        worker.join();
        assert(passed);
        control->Pause();
        std::exception_ptr failure;
        std::thread parked([&] {
            try {
                control->Checkpoint();
            } catch (...) {
                failure = std::current_exception();
            }
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        assert(!failure);
        control->Cancel();
        parked.join();
        CheckTransferFailure<TransferCancelled>(failure, "cancel while paused");
    }
    std::error_code ignored;
    fs::remove_all(dir, ignored);
    std::cout << "Pause, resume, skip and cancel control checks passed\n";
}

int wmain(int argc,wchar_t** argv) {
    _set_error_mode(_OUT_TO_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    std::cout << std::unitbuf;
    if(argc==3 && std::wstring_view(argv[1])==L"--apply-update") return RunInstaller(argv[2],[](const auto&){});
    try { Parsing(); Transactions(); HostTransactions(); Packages(); SingleHostPackage(); HostAssetPackage(); Helpers(); NetworkPolicy(); TransferPauseSkipCancel(); std::cout<<"All updater checks passed\n"; }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
