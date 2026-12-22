#include "steam_session.h"
#include <windows.h>
#include <wintrust.h>
#include <softpub.h>
#include <string_view>

namespace pal4::inject::launcher {
namespace {
// Win32 ABI for the pinned interfaces in Valve's SDK 1.54 (isteamclient.h,
// isteamapps.h, isteamutils.h). Never substitute a newer interface version.
// Unused methods preserve slot order and are never called.
struct Apps008 {
    virtual bool BIsSubscribed() = 0;
    virtual void LowViolence() = 0;
    virtual void Cybercafe() = 0;
    virtual void Vac() = 0;
    virtual void Language() = 0;
    virtual void Languages() = 0;
    virtual bool BIsSubscribedApp(unsigned app) = 0;
};
struct Utils010 {
    virtual void AppActive() = 0;
    virtual void ComputerActive() = 0;
    virtual void Universe() = 0;
    virtual void ServerTime() = 0;
    virtual void Country() = 0;
    virtual void ImageSize() = 0;
    virtual void ImageRGBA() = 0;
    virtual void ServerIP() = 0;
    virtual void Battery() = 0;
    virtual unsigned GetAppID() = 0;
};
struct Client020 {
    virtual int CreateSteamPipe() = 0;
    virtual bool BReleaseSteamPipe(int) = 0;
    virtual int ConnectToGlobalUser(int) = 0;
    virtual void CreateLocalUser() = 0;
    virtual void ReleaseUser(int, int) = 0;
    virtual void User() = 0;
    virtual void GameServer() = 0;
    virtual void Binding() = 0;
    virtual void Friends() = 0;
    virtual Utils010* GetISteamUtils(int, const char*) = 0;
    virtual void Matchmaking() = 0;
    virtual void Servers() = 0;
    virtual void Generic() = 0;
    virtual void Stats() = 0;
    virtual void ServerStats() = 0;
    virtual Apps008* GetISteamApps(int, int, const char*) = 0;
};

bool ValveSigned(const std::filesystem::path& dll) {
    WINTRUST_FILE_INFO file{};
    file.cbStruct = sizeof(file);
    file.pcwszFilePath = dll.c_str();
    WINTRUST_DATA trust{};
    trust.cbStruct = sizeof(trust);
    trust.dwUIChoice = WTD_UI_NONE;
    trust.dwUnionChoice = WTD_CHOICE_FILE;
    trust.pFile = &file;
    trust.dwStateAction = WTD_STATEACTION_VERIFY;
    trust.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_NONE;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    bool valid = false;
    if (WinVerifyTrust(nullptr, &action, &trust) == ERROR_SUCCESS) {
        auto data = WTHelperProvDataFromStateData(trust.hWVTStateData);
        auto signer = data ? WTHelperGetProvSignerFromChain(data, 0, FALSE, 0) : nullptr;
        auto cert = signer ? WTHelperGetProvCertFromChain(signer, 0) : nullptr;
        wchar_t publisher[128]{};
        if (cert && cert->pCert && CertGetNameStringW(cert->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE,
                0, nullptr, publisher, _countof(publisher))) {
            std::wstring_view name(publisher);
            valid = name == L"Valve Corp." || name == L"Valve" || name == L"Valve Corporation";
        }
    }
    trust.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &action, &trust);
    return valid;
}

struct Session {
    HMODULE module{};
    Client020* client{};
    int pipe{}, user{};
    ~Session() {
        if (user) client->ReleaseUser(pipe, user);
        if (pipe) client->BReleaseSteamPipe(pipe);
        // The Steam client can have worker threads until process termination.
        // Leave the module mapped until this launcher exits.
    }
};
} // namespace

const wchar_t* LaunchWithSteamTime(const std::filesystem::path& game, const std::filesystem::path& steam) {
    const auto dll = steam.parent_path() / L"steamclient.dll";
    DWORD pid{}, size = sizeof(pid);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam\\ActiveProcess", L"pid",
            RRF_RT_REG_DWORD, nullptr, &pid, &size) != ERROR_SUCCESS || !pid)
        return L"请先打开 Steam 并登录，再启动游戏。也可以取消勾选「记录 Steam 游戏时长」。";
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    wchar_t path[32768]{};
    DWORD length = _countof(path);
    std::error_code ec;
    bool active = process && QueryFullProcessImageNameW(process, 0, path, &length) &&
                  std::filesystem::equivalent(path, steam, ec);
    if (process) CloseHandle(process);
    if (!active) return L"请打开安装《仙剑四》的 Steam 客户端并登录，再启动游戏。";
    DWORD running{};
    size = sizeof(running);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam\\Apps\\681820", L"Running",
            RRF_RT_REG_DWORD, nullptr, &running, &size) == ERROR_SUCCESS && running)
        return L"Steam 显示《仙剑四》已在运行。请等游戏完全退出后再试。";
    if (!ValveSigned(dll)) return L"无法验证 Steam 客户端文件，请检查 Steam 安装或取消勾选「记录 Steam 游戏时长」。";

    // These variables exist only in this launcher and its game process.
    constexpr auto unavailable = L"无法连接 Steam。请确认已登录并更新 Steam，或取消勾选「记录 Steam 游戏时长」。";
    if (!SetEnvironmentVariableW(L"SteamAppId", L"681820") ||
        !SetEnvironmentVariableW(L"SteamGameId", L"681820")) return unavailable;
    Session session;
    session.module = LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!session.module) return unavailable;
    using Factory = Client020* (__cdecl*)(const char*, int*);
    auto factory = reinterpret_cast<Factory>(GetProcAddress(session.module, "CreateInterface"));
    if (!factory || !(session.client = factory("SteamClient020", nullptr))) return unavailable;
    auto client = session.client;
    session.pipe = client->CreateSteamPipe();
    if (!session.pipe) return unavailable;
    session.user = client->ConnectToGlobalUser(session.pipe);
    if (!session.user) return unavailable;
    auto utils = client->GetISteamUtils(session.pipe, "SteamUtils010");
    auto apps = client->GetISteamApps(session.user, session.pipe, "STEAMAPPS_INTERFACE_VERSION008");
    if (!utils || !apps || utils->GetAppID() != 681820) return unavailable;
    if (!apps->BIsSubscribedApp(681820)) return L"当前 Steam 账号未获得《仙剑四》授权，请检查登录账号。";

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(game.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr,
                        game.parent_path().c_str(), &startup, &child)) return L"无法启动游戏。";
    CloseHandle(child.hThread);
    WaitForSingleObject(child.hProcess, INFINITE);
    CloseHandle(child.hProcess);
    return nullptr;
}
} // namespace pal4::inject::launcher
