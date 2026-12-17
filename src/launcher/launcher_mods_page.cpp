#include "launcher_mods_page.h"
#include "catalog_groups.h"
#include "mod_feed_refresh.h"
#include "bundled_mods.h"
#include "imgui_host.h"
#include "pal4inject/runtime_paths.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <windows.h>
#include <commdlg.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include "imgui.h"
#include "imgui_internal.h"
#include "update_arrow_button.h"
#include "../mods/game_profile.h"
#include "../mods/catalog_urls.h"
#include "../mods/panel.h"
#include "../mods/store.h"

#ifdef _MSC_VER
#pragma comment(lib, "Comdlg32.lib")
#endif

namespace pal4::inject::launcher {
namespace {

using pal4::mods::AuthorApproval;
using pal4::mods::CatalogEntry;
using pal4::mods::Installed;
using pal4::mods::Manifest;
using pal4::mods::ModSupport;
using pal4::mods::Store;
using pal4::mods::Update;
using Clock = std::chrono::steady_clock;

using pal4::mods::kOfficialCatalogUrl;

// Fixed layout sizes are authored at 96 DPI; scale them with the host so they
// stay proportional to the DPI-scaled fonts on scaled Windows desktops.
float Px(const float value) {
    return value * ImGuiHostDpiScale();
}

struct OfficialCatalog {
    bool needs_refresh = true;
    std::optional<std::vector<CatalogEntry>> entries;
    std::vector<std::string> warnings;
    std::string error;
};

struct ResourceProvider {
    std::string path;
    std::string name;
    int alternatives = 0;
};

enum class BootModKind {
    configured,
    loaded,
    load_failed,
    registration_failed,
    package_upgrade_required,
    conflict,
};

struct BootMod {
    BootModKind kind = BootModKind::configured;
    std::string version;
};

struct BootReport {
    std::string host_status;
    std::string build;
    std::unordered_map<std::string, BootMod> mods;
    bool safe = false;
};

struct LocalMods {
    std::vector<Installed> installed;
    std::map<std::string, ResourceProvider> resources;
};

struct GameFile {
    const pal4::mods::GameProfile* profile = nullptr;
    bool found = false;
};

struct HostStatus {
    BootReport boot;
    bool safe_next_launch = false;
};

struct InstallReview {
    std::string prompt;
    std::function<void(Store&, const Store::TransferProgress&)> install;
    const char* success;
};

enum class JobKind { operation, select_game, initialize, official_catalog, host_status, settings };

struct JobResult {
    std::filesystem::path selected_executable;
    std::optional<std::vector<CatalogEntry>> preview;
    std::optional<std::vector<CatalogEntry>> catalog;
    std::vector<std::string> catalog_warnings;
    std::optional<CatalogEntry> source;
    std::optional<LocalMods> local;
    std::optional<GameFile> game;
    std::optional<HostStatus> status;
    std::optional<InstallReview> review;
    std::string erase_update;
    std::string message;
    std::string error;
    bool recheck_updates = false;
};

struct ModSettingsWindow {
    std::string id;
    std::string version;
    std::string title;
    std::string feedback;
    nlohmann::json saved;
    nlohmann::json draft;
    pal4::mods::PanelState panel;
};

struct ModSupportSection {
    ModSupport action;
    ImGuiImage image;
};

struct ModSupportWindow {
    std::string title;
    std::string name;
    std::optional<ModSupportSection> feedback;
    std::optional<ModSupportSection> sponsor;
};

struct TransferStatus {
    Store::TransferPhase phase;
    std::uint64_t downloaded;
    std::uint64_t total;
    std::string item;
    std::size_t item_index = 0;
    std::size_t item_count = 0;
};

struct CatalogBatchItem {
    CatalogEntry entry;
    bool trust_new_key = false;
};

struct TransferState {
    std::mutex mutex;
    std::optional<TransferStatus> status;
};

struct InstallFeedback {
    ImGuiID anchor;
    std::string message;
};

std::filesystem::path ManagerFolder();

struct ModsPage {
    std::filesystem::path executable;
    std::optional<GameFile> game;
    std::vector<Installed> installed;
    std::map<std::string, ResourceProvider> resources;
    std::array<char, 512> resource_query{};
    std::unordered_map<std::string, Update> updates;
    std::vector<CatalogEntry> catalog;
    std::vector<std::string> catalog_warnings;
    std::optional<CatalogEntry> author_source;
    bool reveal_author_source = false;
    OfficialCatalog official;
    ModFeedRefresh feeds{[](const CatalogEntry& entry) {
        // Only the URL, ID and pinned public key participate in a feed read.
        return Store(ManagerFolder()).ReadCatalogUpdate(entry);
    }};
    std::future<JobResult> job;
    std::shared_ptr<TransferState> transfer;
    std::optional<InstallFeedback> install_feedback;
    JobKind job_kind = JobKind::operation;
    std::string message;
    std::string edit_id;
    std::optional<ModSettingsWindow> settings_window;
    std::optional<ModSupportWindow> support_window;
    std::array<char, 2048> author_url{};
    std::array<char, 2048> catalog_url{};
    std::array<char, 2048> edit_update_url{};
    Clock::time_point check_after{};
    Clock::time_point poll_status_after{};
    HostStatus status;
};

ModsPage& ModPageState() {
    static ModsPage page;
    return page;
}

std::filesystem::path BrowseFile(const wchar_t* filter) {
    std::array<wchar_t, 32768> selected{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = GetActiveWindow();
    dialog.lpstrFile = selected.data();
    dialog.nMaxFile = static_cast<DWORD>(selected.size());
    dialog.lpstrFilter = filter;
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&dialog) ? std::filesystem::path(selected.data())
                                    : std::filesystem::path();
}

std::filesystem::path BrowseGameDirectory() {
    const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(apartment)) throw std::runtime_error("无法打开游戏目录选择窗口。");
    struct ComScope { ~ComScope() { CoUninitialize(); } } com_scope;
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(__uuidof(FileOpenDialog), nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(dialog.GetAddressOf())))) {
        throw std::runtime_error("无法打开游戏目录选择窗口。");
    }
    dialog->SetTitle(L"选择原版游戏目录");
    dialog->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
    const auto result = dialog->Show(GetActiveWindow());
    if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    Microsoft::WRL::ComPtr<IShellItem> selected;
    PWSTR path = nullptr;
    if (FAILED(result) || FAILED(dialog->GetResult(selected.GetAddressOf())) ||
        FAILED(selected->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        throw std::runtime_error("无法读取选中的游戏目录。");
    }
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owner(path, CoTaskMemFree);
    return path;
}

std::filesystem::path BrowseZip() {
    return BrowseFile(L"MOD 压缩包 (*.zip)\0*.zip\0全部文件 (*.*)\0*.*\0");
}

std::string BrowseModSettingFile(const nlohmann::json& extensions) {
    std::wstring filter;
    if (!extensions.empty()) {
        std::wstring pattern;
        for (const auto& extension : extensions) {
            if (!pattern.empty()) pattern += L';';
            pattern += L"*.";
            const auto& ascii = extension.get_ref<const std::string&>();
            pattern.append(ascii.begin(), ascii.end());
        }
        filter = L"指定文件 (" + pattern + L")";
        filter.push_back(L'\0');
        filter += pattern;
        filter.push_back(L'\0');
    }
    constexpr wchar_t all_files[] = L"全部文件 (*.*)\0*.*\0";
    filter.append(all_files, std::size(all_files));
    const auto path = BrowseFile(filter.c_str()).u8string();
    return {path.begin(), path.end()};
}

std::filesystem::path ManagerFolder() {
    std::array<wchar_t, 32768> path{};
    const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    return length && length < path.size() ? std::filesystem::path(path.data()).parent_path()
                                          : std::filesystem::path();
}

bool CanOpenHomepage(const std::string& link) {
    return link.starts_with("https://") && link.size() > 8 &&
        std::none_of(link.begin(), link.end(), [](unsigned char c) { return c <= 0x20 || c == 0x7f; });
}

void DrawAuthor(const std::string& name, const std::string& homepage) {
    if (!name.empty() && CanOpenHomepage(homepage)) {
        ImGui::TextLinkOpenURL(name.c_str(), homepage.c_str());
    } else {
        ImGui::TextWrapped("%s", name.c_str());
    }
}

bool ConfirmModAction(const std::string& prompt, const wchar_t* title) {
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, prompt.data(),
                                         static_cast<int>(prompt.size()), nullptr, 0);
    if (size <= 0) return false;
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, prompt.data(), static_cast<int>(prompt.size()),
                             wide.data(), size)) {
        return false;
    }
    return MessageBoxW(GetActiveWindow(), wide.c_str(), title,
                       MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) == IDYES;
}

std::string AuthorPrompt(const std::string& name, const std::string& public_key) {
    return "允许 " + name + " 的代码在游戏进程中执行？\n\n"
        "请先向作者确认下面的公钥。后续更新使用该公钥验证。\n\n" + public_key;
}

std::string ResourceKey(std::string path) {
    for (char& c : path) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 'a' - 'A');
        if (c == '\\') c = '/';
    }
    return path;
}

LocalMods ReadLocalMods(const Store& store, const pal4::mods::GameProfile* profile) {
    LocalMods local;
    local.installed = store.List();
    if (!profile) return local;

    for (const auto& mod : local.installed) {
        const auto& manifest = mod.manifest;
        if (!mod.enabled || !mod.error.empty() || !mod.dependency_issue.empty() ||
            !pal4::mods::IsCompatible(manifest, profile->id)) {
            continue;
        }
        for (const auto& file : mod.manifest.files) {
            const auto path = ResourceKey(file.path);
            if (!path.starts_with("gamedata/")) continue;
            auto [entry, inserted] = local.resources.try_emplace(path,
                ResourceProvider{file.path, mod.manifest.name});
            if (!inserted) ++entry->second.alternatives;
        }
    }
    return local;
}

template<class Action>
bool StartJob(ModsPage& page, JobKind kind, const char* progress, Action action) {
    if (page.job.valid()) return false;
    try {
        page.job = std::async(std::launch::async, std::move(action));
        page.job_kind = kind;
        if (progress) page.message = progress;
        return true;
    } catch (const std::exception& error) {
        if (kind == JobKind::official_catalog) page.official.error = error.what();
        else if (kind != JobKind::host_status) page.message = error.what();
        return false;
    }
}

template<class Action>
bool BeginJob(ModsPage& page, JobKind kind, const char* progress, Action action) {
    if (page.executable.empty()) return false;
    return StartJob(page, kind, progress, [executable = page.executable, action = std::move(action)]() mutable {
        auto store = Store::ForGame(executable, ManagerFolder());
        return action(store);
    });
}

template<class Action>
void BeginTransferJob(ModsPage& page, ImGuiID anchor, const char* message, Action action) {
    auto state = std::make_shared<TransferState>();
    const bool started = BeginJob(page, JobKind::operation, nullptr,
        [state, action = std::move(action)](Store& store) {
            return action(store, [state](Store::TransferPhase phase, std::uint64_t downloaded, std::uint64_t total) {
                std::scoped_lock lock(state->mutex);
                state->status = TransferStatus{phase, downloaded, total};
            });
        });
    if (started) {
        page.transfer = std::move(state);
        page.install_feedback = InstallFeedback{anchor, message};
        page.message.clear();
    }
}

template<class Action>
void Perform(ModsPage& page, Action action, const char* success, bool recheck_updates = false) {
    BeginJob(page, JobKind::operation, "正在保存 MOD 更改…",
        [action = std::move(action), profile = page.game->profile, success, recheck_updates](Store& store) {
            action(store);
            JobResult result;
            result.local = ReadLocalMods(store, profile);
            result.message = success;
            result.recheck_updates = recheck_updates;
            return result;
        });
}

void CollectJob(ModsPage& page, std::filesystem::path& target) {
    if (!page.job.valid() || page.job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    JobResult result;
    try {
        result = page.job.get();
    } catch (const std::exception& error) {
        result.error = error.what();
    }
    const bool install_finished = static_cast<bool>(std::exchange(page.transfer, nullptr));
    if (page.executable != target) return;
    if (page.job_kind == JobKind::official_catalog) {
        if (result.catalog) {
            page.official.entries = std::move(result.catalog);
            page.official.warnings = std::move(result.catalog_warnings);
        }
        page.official.error = std::move(result.error);
        return;
    }
    if (page.job_kind == JobKind::host_status) {
        if (result.status) page.status = std::move(*result.status);
        return;
    }
    if (page.job_kind == JobKind::settings && page.settings_window) {
        auto& settings = *page.settings_window;
        settings.feedback = result.error.empty() ? result.message : result.error;
        if (result.error.empty()) settings.saved = settings.draft;
    }
    if (!result.error.empty()) {
        auto& message = install_finished ? page.install_feedback->message : page.message;
        message = std::move(result.error);
        return;
    }
    if (page.job_kind == JobKind::select_game) {
        target = std::move(result.selected_executable);
        page.message.clear();
        return;
    }
    if (result.game) page.game = result.game;
    if (result.status) page.status = std::move(*result.status);
    if (result.local) {
        page.installed = std::move(result.local->installed);
        page.resources = std::move(result.local->resources);
        page.edit_id.clear();
    }
    if (result.preview) page.official.entries = std::move(result.preview);
    if (!result.erase_update.empty()) page.updates.erase(result.erase_update);
    if (result.catalog) {
        page.catalog = std::move(*result.catalog);
        page.catalog_warnings = std::move(result.catalog_warnings);
    }
    if (result.source) {
        page.author_source = std::move(*result.source);
        page.reveal_author_source = true;
    }
    if (result.recheck_updates) {
        page.updates.clear();
        page.check_after = Clock::now();
    }
    auto& message = install_finished ? page.install_feedback->message : page.message;
    message = std::move(result.message);
    if (result.review) {
        const auto anchor = page.install_feedback->anchor;
        if (ConfirmModAction(result.review->prompt, L"确认 MOD 作者")) {
            BeginTransferJob(page, anchor, "正在准备安装…",
                [review = std::move(*result.review), profile = page.game->profile]
                (Store& store, const Store::TransferProgress& progress) {
                    review.install(store, progress);
                    JobResult installed;
                    installed.local = ReadLocalMods(store, profile);
                    installed.message = review.success;
                    installed.recheck_updates = true;
                    return installed;
                });
        } else {
            message = "已取消安装";
        }
    }
}

void SelectGameDirectory(ModsPage& page, const std::filesystem::path& directory) {
    StartJob(page, JobKind::select_game, "正在核对原版游戏目录，必要时补装 PAL4.exe…", [directory] {
        JobResult result;
        if (!pal4::mods::HasGameResources(directory)) {
            throw std::runtime_error("这里没有原版游戏资源。请选择含 gamedata 的实际游戏目录。");
        }
        const auto executable = directory / "PAL4.exe";
        if (pal4::mods::PrepareGameExecutable(executable, ManagerFolder(), result.error)) {
            result.selected_executable = executable;
        }
        return result;
    });
}

void CheckUpdates(ModsPage& page) {
    page.feeds.Check(page.installed);
    page.check_after = Clock::now() + std::chrono::minutes(20);
}

std::string_view LogField(std::string_view line, const std::string_view key) {
    while (!line.empty()) {
        const auto split = line.find(' ');
        const auto token = line.substr(0, split);
        if (token.starts_with(key)) return token.substr(key.size());
        if (split == line.npos) return {};
        line.remove_prefix(split + 1);
    }
    return {};
}

void RecordBootMod(BootReport& report, const std::string_view line) {
    constexpr std::pair<std::string_view, BootModKind> events[] = {
        {"mod_enabled ", BootModKind::configured},
        {"mod_loaded ", BootModKind::loaded},
        {"mod_load_failed ", BootModKind::load_failed},
        {"mod_registration_failed ", BootModKind::registration_failed},
        {"mod_conflict ", BootModKind::conflict},
    };
    for (const auto& [prefix, kind] : events) {
        if (!line.starts_with(prefix)) continue;
        const auto id = LogField(line, "id=");
        if (id.empty()) return;
        auto& outcome = report.mods[std::string(id)];
        if (kind == BootModKind::registration_failed && outcome.kind == BootModKind::conflict) {
            return;
        }
        const auto version = LogField(line, "version=");
        outcome.kind = kind == BootModKind::registration_failed &&
            LogField(line, "reason=") == "package_upgrade_required"
            ? BootModKind::package_upgrade_required : kind;
        if (!version.empty()) outcome.version = version;
        return;
    }
}

BootReport ReadHostStatus(const std::filesystem::path& directory) {
    BootReport report;
    std::ifstream log(directory / "mod_host.log", std::ios::binary | std::ios::ate);
    if (!log) {
        report.host_status = "尚无宿主启动记录";
        return report;
    }
    const auto count = log.tellg();
    if (count < 0) {
        report.host_status = "无法读取宿主日志";
        return report;
    }
    constexpr std::streamoff kMaxTailBytes = 64 * 1024;
    const auto read_bytes = (std::min)(static_cast<std::streamoff>(count), kMaxTailBytes);
    log.seekg(-read_bytes, std::ios::end);
    std::string tail(static_cast<std::size_t>(read_bytes), '\0');
    log.read(tail.data(), read_bytes);
    tail.resize(static_cast<std::size_t>(log.gcount()));

    report.host_status = "启动日志存在，最近会话信息不完整";
    std::istringstream events(tail);
    for (std::string event; std::getline(events, event);) {
        if (!event.empty() && event.back() == '\r') event.pop_back();
        if (event.starts_with("mod_host_start ")) {
            report = {};
            report.build = LogField(event, "build=");
            report.safe = LogField(event, "safe=") == "1";
            if (LogField(event, "mode=") == "d3d9_only") {
                report.host_status = "最近启动：宿主已加载，D3D9 转发模式";
            } else {
                report.host_status = report.safe ? "最近启动：宿主已加载，安全模式"
                                                 : "最近启动：宿主已加载";
            }
        } else if (event.starts_with("mod_host_passthrough ")) {
            report = {};
            report.host_status = "最近启动：未知游戏指纹，已直接转发 D3D9";
        } else if (!report.build.empty()) {
            if (event == "mod_phase=ready") {
                report.host_status = report.safe ? "最近启动：宿主已就绪，安全模式"
                                                 : "最近启动：宿主已就绪";
            } else if (event == "mod_phase=hook_registration_failed" ||
                       event == "mod_phase=bootstrap_failed") {
                report.host_status = "最近启动：宿主加载后出现注册错误";
            } else {
                RecordBootMod(report, event);
            }
        }
    }
    return report;
}

HostStatus ReadStatus(const std::filesystem::path& data) {
    std::error_code error;
    return {ReadHostStatus(data), std::filesystem::exists(data / "disable-mods", error)};
}

void ReadGame(ModsPage& page) {
    BeginJob(page, JobKind::initialize, "正在识别游戏并读取 MOD…",
        [executable = page.executable](Store& store) {
            std::error_code error;
            JobResult result;
            result.game = GameFile{pal4::mods::IdentifyGame(executable),
                std::filesystem::is_regular_file(executable, error)};
            if (result.game->profile) {
                try {
                    if (ProvisionBundledMods(executable, ManagerFolder())) {
                        result.message = "官方 MOD 已预装，宽屏与 HUD 和 SDL 手柄默认启用。";
                    }
                } catch (const std::exception& error) {
                    result.message = std::string("预装官方 MOD 失败：") + error.what();
                }
                result.local = ReadLocalMods(store, result.game->profile);
                result.status = ReadStatus(pal4::inject::PackagedPayloadDirectory(executable.parent_path()));
                try {
                    result.preview = store.ReadCachedCatalog(kOfficialCatalogUrl);
                } catch (const std::exception&) {
                    // First visit or no usable cache. Still fetch when the tab opens.
                }
            }
            return result;
        });
}

void PollHostStatus(ModsPage& page) {
    if (Clock::now() < page.poll_status_after) return;
    const auto data = pal4::inject::PackagedPayloadDirectory(page.executable.parent_path());
    if (BeginJob(page, JobKind::host_status, nullptr, [data](Store&) {
        JobResult result;
        result.status = ReadStatus(data);
        return result;
    })) page.poll_status_after = Clock::now() + std::chrono::seconds(2);
}

std::string ModBootStatus(const ModsPage& page, const Manifest& manifest) {
    const auto& boot = page.status.boot;
    if (boot.build.empty()) return "无会话记录";
    if (!page.game->profile || boot.build != page.game->profile->id) return "不同游戏版本";
    if (boot.safe) return "安全模式";
    const auto event = boot.mods.find(manifest.id);
    if (event == boot.mods.end()) return "本次会话无记录";

    const auto& outcome = event->second;
    if (!outcome.version.empty() && outcome.version != manifest.version) {
        return "上次为 " + outcome.version;
    }
    switch (outcome.kind) {
    case BootModKind::configured: return "配置已启用";
    case BootModKind::loaded: return "DLL 已注册";
    case BootModKind::load_failed: return "DLL 加载失败";
    case BootModKind::registration_failed: return "DLL 注册失败";
    case BootModKind::package_upgrade_required: return "请更新此 MOD";
    case BootModKind::conflict: return "入口冲突";
    }
    return "本次会话无记录";
}

std::string CompatibilityMessage(const ModsPage& page, const Manifest& manifest) {
    const auto profile = page.game->profile;
    if (pal4::mods::IsCompatible(manifest, profile->id)) return {};
    return "MOD 未声明支持当前游戏档案 " + std::string(profile->id) + "。";
}

void ImportPackage(ModsPage& page, ImGuiID anchor, std::filesystem::path archive) {
    if (archive.empty()) return;
    BeginTransferJob(page, anchor, "正在校验 MOD 压缩包…",
        [archive = std::move(archive), profile = page.game->profile]
        (Store& store, const Store::TransferProgress& report) {
            JobResult result;
            const auto manifest = store.InspectPackage(archive);
            if (!manifest.public_key.empty() && store.PinnedKey(manifest.id) != manifest.public_key) {
                auto prompt = AuthorPrompt(manifest.author + " · " + manifest.name, manifest.public_key);
                result.review = InstallReview{std::move(prompt),
                    [archive, approval = AuthorApproval{manifest.id, manifest.public_key}]
                    (Store& target, const Store::TransferProgress& report_install) {
                        report_install(Store::TransferPhase::installing, 0, 0);
                        target.InstallPackage(archive, approval);
                    }, "MOD 已安装"};
                return result;
            }
            report(Store::TransferPhase::installing, 0, 0);
            store.InstallPackage(archive);
            result.local = ReadLocalMods(store, profile);
            result.message = "MOD 已安装";
            result.recheck_updates = true;
            return result;
        });
}

void DrawGlobalModsToggle(ModsPage& page, const std::filesystem::path& target) {
    const bool ready = page.executable == target && page.game && page.game->profile;
    bool enabled = ready && !page.status.safe_next_launch;
    ImGui::BeginDisabled(!ready || page.job.valid());
    if (ImGui::Checkbox("启用 MOD", &enabled)) {
        const auto data = pal4::inject::PackagedPayloadDirectory(page.executable.parent_path());
        const auto marker = data / "disable-mods";
        BeginJob(page, JobKind::operation, "正在保存 MOD 总开关…", [data, marker, enabled](Store&) {
            if (!enabled) {
                std::filesystem::create_directories(data);
                const HANDLE file = CreateFileW(marker.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                    nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (file == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS) {
                    throw std::runtime_error("无法保存 MOD 总开关");
                }
                if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
            } else {
                std::filesystem::remove(marker);
            }
            JobResult result;
            result.status = ReadStatus(data);
            result.message = "MOD 总开关已保存，下次启动生效。";
            return result;
        });
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("下次启动生效。关闭后保留各 MOD 的勾选和设置。");
    }
    ImGui::EndDisabled();
}

void DrawInstallActions(ModsPage& page) {
    ImGui::Text("游戏版本：%s", std::string(page.game->profile->name).c_str());
    ImGui::TextDisabled("%s", page.status.boot.host_status.c_str());
    ImGui::BeginDisabled(page.job.valid() || page.feeds.Checking());
    if (ImGui::Button("检查 MOD 更新")) {
        CheckUpdates(page);
        page.message = page.feeds.Total() ? "" : "没有可检查更新的 MOD";
    }
    ImGui::EndDisabled();
    if (page.feeds.Total()) {
        ImGui::SameLine();
        if (page.feeds.Checking()) {
            ImGui::TextDisabled("正在检查 %zu/%zu", page.feeds.Done(), page.feeds.Total());
        } else {
            ImGui::TextDisabled("发现 %zu 项更新", page.updates.size());
            if (page.feeds.Failures()) {
                ImGui::SameLine();
                ImGui::TextDisabled("，%zu 项检查失败", page.feeds.Failures());
            }
        }
    }
}

std::string FormatFileSize(std::uint64_t bytes) {
    constexpr auto kib = 1024ULL;
    constexpr auto mib = kib * 1024;
    constexpr auto gib = mib * 1024;
    char text[32]{};
    if (bytes >= gib) std::snprintf(text, sizeof(text), "%.2f GiB", static_cast<double>(bytes) / gib);
    else if (bytes >= mib) std::snprintf(text, sizeof(text), "%.2f MiB", static_cast<double>(bytes) / mib);
    else if (bytes >= kib) std::snprintf(text, sizeof(text), "%.1f KiB", static_cast<double>(bytes) / kib);
    else std::snprintf(text, sizeof(text), "%llu B", static_cast<unsigned long long>(bytes));
    return text;
}

void DrawInstallFeedback(const ModsPage& page, ImGuiID anchor) {
    if (!page.install_feedback || page.install_feedback->anchor != anchor) return;

    std::optional<TransferStatus> transfer;
    if (page.transfer) {
        std::scoped_lock lock(page.transfer->mutex);
        transfer = page.transfer->status;
    }
    if (!transfer) {
        ImGui::TextWrapped("%s", page.install_feedback->message.c_str());
        return;
    }
    if (transfer->item_count > 0 && !transfer->item.empty()) {
        ImGui::TextWrapped("正在安装 %zu/%zu：%s",
            transfer->item_index, transfer->item_count, transfer->item.c_str());
    }

    switch (transfer->phase) {
    case Store::TransferPhase::downloading: {
        if (!transfer->total) {
            ImGui::TextWrapped("已下载 %s", FormatFileSize(transfer->downloaded).c_str());
            break;
        }
        const auto completed = std::min(transfer->downloaded, transfer->total);
        const double fraction = static_cast<double>(completed) / transfer->total;
        const auto percent = std::to_string(static_cast<int>(fraction * 100)) + "%";
        ImGui::ProgressBar(static_cast<float>(fraction), ImVec2(-1.0F, 0.0F), percent.c_str());
        ImGui::TextWrapped("%s / %s", FormatFileSize(completed).c_str(), FormatFileSize(transfer->total).c_str());
        break;
    }
    case Store::TransferPhase::verifying:
        ImGui::TextWrapped("正在校验…");
        break;
    case Store::TransferPhase::extracting:
        ImGui::TextWrapped("正在解压…");
        break;
    case Store::TransferPhase::installing:
        ImGui::TextWrapped("正在安装…");
        break;
    }
}

void DrawFileSize(std::optional<std::uint64_t> bytes) {
    if (!bytes) ImGui::TextDisabled("—");
    else ImGui::TextUnformatted(FormatFileSize(*bytes).c_str());
}

void DrawCatalogReleaseColumns(ModsPage& page, const CatalogEntry& entry) {
    const bool visible = ImGui::IsItemVisible();
    ImGui::TableSetColumnIndex(1);
    const auto* verified = page.feeds.Lookup(entry, visible &&
        !(page.job.valid() && page.job_kind == JobKind::official_catalog));
    ImGui::TextUnformatted(verified ? verified->version.c_str() : entry.version.c_str());
    ImGui::TableSetColumnIndex(2);
    DrawFileSize(verified ? std::optional{verified->size} : entry.download_size);
}

void DownloadCatalogMod(ModsPage& page, ImGuiID anchor, const CatalogEntry& entry) {
    BeginTransferJob(page, anchor, "正在检查 MOD 作者…",
        [entry, profile = page.game->profile](Store& store, const Store::TransferProgress& progress) {
        JobResult result;
        if (!entry.public_key.empty() && store.PinnedKey(entry.id) != entry.public_key) {
            result.review = InstallReview{AuthorPrompt(entry.author + " · " + entry.name, entry.public_key),
                [entry](Store& target, const Store::TransferProgress& report) {
                    target.InstallFromCatalog(entry, true, report);
                }, "MOD 已安装"};
        } else {
            store.InstallFromCatalog(entry, false, progress);
            result.local = ReadLocalMods(store, profile);
            result.message = "MOD 已安装";
            result.recheck_updates = true;
        }
        return result;
    });
}

void DrawCatalogDescription(std::string_view description) {
    if (description.empty()) return;

    std::string one_line;
    auto preview = description;
    if (description.find_first_of("\r\n") != std::string_view::npos) {
        one_line.reserve(description.size());
        for (auto it = description.begin(); it != description.end(); ++it) {
            if (*it == '\r' && it + 1 != description.end() && it[1] == '\n') continue;
            one_line.push_back(*it == '\r' || *it == '\n' ? ' ' : *it);
        }
        preview = one_line;
    }

    const auto* preview_end = preview.data() + preview.size();
    const ImVec2 text_size = ImGui::CalcTextSize(preview.data(), preview_end);
    const float width = std::min(text_size.x, ImGui::GetContentRegionAvail().x);
    if (width <= 0.0F) return;

    const ImVec2 start = ImGui::GetCursorScreenPos();
    const float height = ImGui::GetTextLineHeight();
    ImGui::Dummy(ImVec2(width, height));
    if (!ImGui::IsItemVisible()) return;

    const ImVec2 end(start.x + width, start.y + height);
    ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), start, end, end.x,
        preview.data(), preview_end, &text_size);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_NoNavOverride) &&
        ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 28.0F);
        ImGui::TextUnformatted(description.data(), description.data() + description.size());
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

void DrawCatalogRow(ModsPage& page, const CatalogEntry& entry) {
    ImGui::PushID(entry.id.c_str());
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::TextWrapped("%s", entry.name.c_str());
    DrawCatalogReleaseColumns(page, entry);
    ImGui::TableSetColumnIndex(3);
    if (CanOpenHomepage(entry.homepage)) ImGui::TextLinkOpenURL("主页", entry.homepage.c_str());
    if (ImGui::TableSetColumnIndex(4)) DrawCatalogDescription(entry.description);
    ImGui::TableSetColumnIndex(5);
    const auto installed = std::find_if(page.installed.cbegin(), page.installed.cend(),
        [&](const auto& mod) { return mod.manifest.id == entry.id; });

    const auto install_anchor = ImGui::GetID("##catalog_install_status");
    ImGui::BeginDisabled(page.job.valid());
    if (installed == page.installed.cend()) {
        if (ImGui::SmallButton("安装")) DownloadCatalogMod(page, install_anchor, entry);
    } else if (!installed->error.empty()) {
        ImGui::TextDisabled("需修复");
        if (ImGui::SmallButton("重新安装")) DownloadCatalogMod(page, install_anchor, entry);
    } else {
        ImGui::TextDisabled("已安装 %s", installed->manifest.version.c_str());
        if (installed->manifest.public_key != entry.public_key) {
            if (ImGui::SmallButton("安装此来源")) DownloadCatalogMod(page, install_anchor, entry);
        } else if (installed->update_source.empty()) {
            if (ImGui::SmallButton("关联更新源")) {
                Perform(page, [id = entry.id, url = entry.update_url](Store& store) {
                    store.SetUpdateSource(id, url);
                }, "已关联更新源", true);
            }
        } else if (installed->update_source != entry.update_url) {
            ImGui::TextDisabled("自定义更新源");
        }
    }
    ImGui::EndDisabled();
    DrawInstallFeedback(page, install_anchor);
    ImGui::PopID();
}

bool IsCatalogEntryInstalled(const ModsPage& page, const CatalogEntry& entry) {
    const auto installed = std::find_if(page.installed.cbegin(), page.installed.cend(),
        [&](const auto& mod) { return mod.manifest.id == entry.id; });
    return installed != page.installed.cend() && installed->error.empty();
}

void BeginCatalogBatchInstall(ModsPage& page, ImGuiID anchor, std::vector<CatalogBatchItem> items) {
    auto state = std::make_shared<TransferState>();
    const bool started = BeginJob(page, JobKind::operation, nullptr,
        [state, items = std::move(items), profile = page.game->profile](Store& store) {
            JobResult result;
            std::vector<std::string> failures;
            std::size_t installed = 0;
            for (std::size_t index = 0; index < items.size(); ++index) {
                const auto& item = items[index];
                const auto report = [&](Store::TransferPhase phase, std::uint64_t downloaded, std::uint64_t total) {
                    std::scoped_lock lock(state->mutex);
                    state->status = TransferStatus{phase, downloaded, total,
                        item.entry.name, index + 1, items.size()};
                };
                report(Store::TransferPhase::downloading, 0, 0);
                try {
                    store.InstallFromCatalog(item.entry, item.trust_new_key, report);
                    ++installed;
                } catch (const std::exception& error) {
                    failures.push_back(item.entry.name + "：" + error.what());
                }
            }
            result.local = ReadLocalMods(store, profile);
            result.recheck_updates = true;
            if (failures.empty()) {
                result.message = "已安装 " + std::to_string(installed) + " 个 MOD，下一次启动生效。";
            } else {
                auto message = "已安装 " + std::to_string(installed) + " 个 MOD，" +
                    std::to_string(failures.size()) + " 个安装失败：";
                for (const auto& failure : failures) message += "\n• " + failure;
                result.message = std::move(message);
            }
            return result;
        });
    if (started) {
        page.transfer = std::move(state);
        page.install_feedback = InstallFeedback{anchor, "正在准备批量安装…"};
        page.message.clear();
    }
}

std::string SanitizeSingleLine(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (const unsigned char ch : text) {
        result.push_back(ch < 0x20 || ch == 0x7f ? ' ' : static_cast<char>(ch));
    }
    return result;
}

void InstallCatalogBatch(ModsPage& page, ImGuiID anchor, const std::vector<const CatalogEntry*>& entries,
                         const std::string& scope) {
    struct ChangedKeyEntry {
        std::string name;
        std::string author;
        std::string key;
    };
    std::vector<CatalogBatchItem> items;
    std::vector<std::pair<std::string, std::string>> untrusted;
    std::vector<ChangedKeyEntry> changed_keys;
    std::uint64_t known_size = 0;
    bool has_unknown_size = false;
    try {
        const Store store(page.executable.parent_path());
        for (const auto* entry : entries) {
            if (!entry || IsCatalogEntryInstalled(page, *entry)) continue;
            const auto pinned = store.PinnedKey(entry->id);
            const bool key_changed = !entry->public_key.empty() && !pinned.empty() && pinned != entry->public_key;
            const bool trust = !entry->public_key.empty() && pinned != entry->public_key;
            items.push_back(CatalogBatchItem{*entry, trust});
            if (entry->download_size) known_size += *entry->download_size;
            else has_unknown_size = true;
            if (key_changed) {
                changed_keys.push_back(ChangedKeyEntry{
                    SanitizeSingleLine(entry->name),
                    SanitizeSingleLine(entry->author),
                    entry->public_key});
            } else if (trust && std::none_of(untrusted.begin(), untrusted.end(),
                    [&](const auto& known) { return known.second == entry->public_key; })) {
                untrusted.emplace_back(SanitizeSingleLine(entry->author), entry->public_key);
            }
        }
    } catch (const std::exception& error) {
        page.message = std::string("无法读取 MOD 信任状态：") + error.what();
        return;
    }
    if (items.empty()) {
        page.message = scope + "的 MOD 已全部安装。";
        return;
    }

    auto prompt = "即将依次下载并安装" + scope + "的 " + std::to_string(items.size()) + " 个 MOD";
    if (known_size > 0) {
        prompt += "（约 " + FormatFileSize(known_size) +
            (has_unknown_size ? "，部分 MOD 大小未知" : "") + "）";
    }
    prompt += "。\n\n下载和安装可能耗时较久，期间请保持网络连接，不要关闭启动器。\n\n";
    if (!changed_keys.empty()) {
        prompt += "警告：以下已安装 MOD 的公钥与本地已确认的公钥不同，继续安装将信任新公钥并允许其代码在游戏进程中执行：\n";
        for (const auto& entry : changed_keys) {
            const auto author = entry.author.empty() ? std::string("未署名") : entry.author;
            prompt += "- " + entry.name + "（" + author + "）：" + entry.key + "\n";
        }
        prompt += "\n请务必先向作者确认公钥变更原因。\n\n";
    }
    if (!untrusted.empty()) {
        prompt += "以下作者的公钥尚未确认，继续安装将允许其代码在游戏进程中执行：\n";
        for (const auto& [author, key] : untrusted) {
            prompt += "- " + (author.empty() ? std::string("未署名") : author) + "：" + key + "\n";
        }
        prompt += "\n请先向作者确认上述公钥。后续更新使用该公钥验证。\n\n";
    }
    prompt += "是否继续？";
    if (!ConfirmModAction(prompt, L"确认批量安装 MOD")) {
        page.message = "已取消安装";
        return;
    }
    BeginCatalogBatchInstall(page, anchor, std::move(items));
}

void DrawCatalogEntries(ModsPage& page, const char* table_id, const std::vector<CatalogEntry>& entries,
                        const CatalogEntry* author_source = nullptr, ImGuiID batch_anchor = 0) {
    const auto groups = GroupCatalog(entries, author_source);
    ImGui::PushID(table_id);
    ImGui::Text("%zu 位作者 · %zu 个 MOD", groups.size(), entries.size() + (author_source ? 1u : 0u));
    if (groups.empty()) {
        ImGui::PopID();
        return;
    }
    std::optional<bool> expand_all;
    if (batch_anchor) {
        const auto pending = std::count_if(entries.cbegin(), entries.cend(),
            [&](const CatalogEntry& entry) { return !IsCatalogEntryInstalled(page, entry); });
        ImGui::SameLine();
        ImGui::BeginDisabled(page.job.valid() || pending == 0);
        if (ImGui::SmallButton("一键安装全部")) {
            std::vector<const CatalogEntry*> targets;
            targets.reserve(entries.size());
            for (const auto& entry : entries) targets.push_back(&entry);
            InstallCatalogBatch(page, batch_anchor, targets, "官方目录中尚未安装");
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            if (pending == 0) ImGui::SetTooltip("目录中的 MOD 已全部安装");
            else ImGui::SetTooltip("依次下载并安装尚未安装的 %zu 个 MOD，可能耗时较久", pending);
        }
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("全部展开")) expand_all = true;
    ImGui::SameLine();
    if (ImGui::SmallButton("全部折叠")) expand_all = false;
    if (batch_anchor) DrawInstallFeedback(page, batch_anchor);

    if (ImGui::BeginTable("mods", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn("MOD", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("版本", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 4.8F);
        ImGui::TableSetupColumn("大小", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 6.0F);
        ImGui::TableSetupColumn("链接", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 3.0F);
        ImGui::TableSetupColumn("说明", ImGuiTableColumnFlags_WidthStretch, 2.1F);
        ImGui::TableSetupColumn("状态 / 操作", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 8.2F);
        ImGui::TableHeadersRow();
        for (const auto& group : groups) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            if (expand_all) ImGui::SetNextItemOpen(*expand_all);
            else if (page.reveal_author_source && group.entries.front() == author_source)
                ImGui::SetNextItemOpen(true);
            // Keep the ID independent of row count, position and cache refresh.
            const auto flags = ImGuiTreeNodeFlags_CollapsingHeader | ImGuiTreeNodeFlags_SpanAllColumns |
                ImGuiTreeNodeFlags_LabelSpanAllColumns | (groups.size() == 1 ? ImGuiTreeNodeFlags_DefaultOpen : 0) |
                (batch_anchor ? ImGuiTreeNodeFlags_AllowOverlap : 0);
            const bool group_open = ImGui::TreeNodeEx(group.author.c_str(), flags, "%s    ·    %zu 个 MOD",
                group.author.empty() ? "未署名" : group.author.c_str(), group.entries.size());
            if (batch_anchor) {
                const auto pending = std::count_if(group.entries.cbegin(), group.entries.cend(),
                    [&](const CatalogEntry* entry) { return !IsCatalogEntryInstalled(page, *entry); });
                const ImVec2 header_min = ImGui::GetItemRectMin();
                const ImVec2 header_max = ImGui::GetItemRectMax();
                const float button_width =
                    ImGui::CalcTextSize("安装全部").x + ImGui::GetStyle().FramePadding.x * 2.0F;
                ImGui::PushID(group.author.c_str());
                // The header spans all columns, so submit the button through the
                // background channel that owns that full-width clip rect.
                ImGui::TablePushBackgroundChannel();
                ImGui::SameLine();
                ImGui::SetCursorScreenPos(ImVec2(
                    header_max.x - button_width - ImGui::GetStyle().ItemSpacing.x, header_min.y));
                ImGui::BeginDisabled(page.job.valid() || pending == 0);
                if (ImGui::SmallButton("安装全部")) {
                    const auto author = group.author.empty() ? std::string("未署名") : group.author;
                    InstallCatalogBatch(page, batch_anchor, group.entries, "「" + author + "」");
                }
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    if (pending == 0) ImGui::SetTooltip("该作者的 MOD 已全部安装");
                    else ImGui::SetTooltip("依次下载并安装该作者的 %zu 个 MOD，可能耗时较久", pending);
                }
                ImGui::TablePopBackgroundChannel();
                ImGui::PopID();
            }
            if (!group_open) continue;

            for (const auto* entry : group.entries) {
                if (entry == author_source) ImGui::PushID("author_source");
                DrawCatalogRow(page, *entry);
                if (entry == author_source) ImGui::PopID();
            }
        }
        if (author_source) page.reveal_author_source = false;
        ImGui::EndTable();
    }
    ImGui::PopID();
}

void RefreshOfficialCatalog(ModsPage& page) {
    // The first visit can reuse checks just completed on the installed tab.
    // An explicit refresh also retries failed feeds.
    if (!page.official.needs_refresh) page.feeds.RefreshCatalog();
    page.official.needs_refresh = false;
    page.official.error.clear();
    BeginJob(page, JobKind::official_catalog, nullptr, [](Store& store) {
        JobResult result;
        result.catalog = store.ReadCatalog(kOfficialCatalogUrl, &result.catalog_warnings);
        return result;
    });
}

void DrawCatalogWarnings(const std::vector<std::string>& warnings) {
    if (warnings.empty() || !ImGui::TreeNode("部分目录来源未能刷新")) return;
    for (const auto& warning : warnings) ImGui::TextWrapped("%s", warning.c_str());
    ImGui::TreePop();
}

void DrawOfficialCatalog(ModsPage& page) {
    const auto& catalog = page.official;
    if (catalog.needs_refresh && !page.job.valid()) {
        RefreshOfficialCatalog(page);
    }
    ImGui::BeginDisabled(page.job.valid());
    if (ImGui::Button(catalog.error.empty() ? "刷新官方目录" : "重试官方目录")) {
        RefreshOfficialCatalog(page);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextLinkOpenURL("Gitee 官方清单", kOfficialCatalogUrl);

    if (page.job.valid() && page.job_kind == JobKind::official_catalog) {
        ImGui::TextDisabled(catalog.entries ? "正在刷新官方目录，暂时显示上次结果…" : "正在加载官方目录…");
    } else if (!catalog.error.empty()) {
        ImGui::TextWrapped("官方目录加载失败%s。%s",
            catalog.entries ? "，显示上次结果" : "", catalog.error.c_str());
    }
    if (catalog.entries) {
        DrawCatalogWarnings(catalog.warnings);
        DrawCatalogEntries(page, "official_catalog", *catalog.entries, nullptr,
            ImGui::GetID("##official_catalog_batch_status"));
    }
}

void DrawOtherSources(ModsPage& page) {
    ImGui::SeparatorText("本地导入");
    const auto import_anchor = ImGui::GetID("##import_status");
    ImGui::BeginDisabled(page.job.valid());
    if (ImGui::Button("导入 MOD ZIP")) {
        ImportPackage(page, import_anchor, BrowseZip());
    }
    ImGui::EndDisabled();
    DrawInstallFeedback(page, import_anchor);

    ImGui::Spacing();
    ImGui::SeparatorText("网络安装");
    ImGui::BeginDisabled(page.job.valid());
    ImGui::InputTextWithHint("##catalog", "HTTPS 目录地址", page.catalog_url.data(), page.catalog_url.size());
    ImGui::SameLine();
    if (ImGui::Button("读取目录") && page.catalog_url[0]) {
        page.feeds.RefreshCatalog();
        BeginJob(page, JobKind::operation, "正在读取自定义目录…", [url = std::string(page.catalog_url.data())](Store& store) {
            JobResult result;
            result.catalog = store.ReadCatalog(url, &result.catalog_warnings);
            result.message = "已读取 " + std::to_string(result.catalog->size()) + " 个目录条目";
            return result;
        });
    }
    ImGui::InputTextWithHint("##author_feed", "作者提供的 HTTPS 更新清单",
                             page.author_url.data(), page.author_url.size());
    ImGui::SameLine();
    if (ImGui::Button("读取作者链接") && page.author_url[0]) {
        page.author_source.reset();
        BeginJob(page, JobKind::operation, "正在读取作者链接…", [url = std::string(page.author_url.data())](Store& store) {
            JobResult result;
            result.source = store.InspectSource(url);
            result.message = "已读取作者发布信息";
            return result;
        });
    }
    ImGui::EndDisabled();
    DrawCatalogWarnings(page.catalog_warnings);
    if (page.author_source || !page.catalog.empty()) {
        DrawCatalogEntries(page, "other_catalog", page.catalog, page.author_source ? &*page.author_source : nullptr);
    }
}

void DrawInstalledInfoTooltip(const ModsPage& page, const Installed& mod, const std::string& incompatibility) {
    if (!ImGui::BeginItemTooltip()) return;
    const auto& manifest = mod.manifest;
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 28.0F);
    ImGui::TextUnformatted(manifest.name.c_str());
    ImGui::TextDisabled("%s · %s", manifest.author.c_str(), manifest.version.c_str());
    ImGui::TextDisabled("上次启动：%s", ModBootStatus(page, manifest).c_str());
    if (!manifest.description.empty()) ImGui::TextUnformatted(manifest.description.c_str());
    if (!incompatibility.empty()) ImGui::TextUnformatted(incompatibility.c_str());
    if (!mod.dependency_issue.empty()) ImGui::TextUnformatted(mod.dependency_issue.c_str());
    if (!mod.error.empty()) {
        ImGui::TextUnformatted(mod.error.c_str());
    } else {
        if (const auto update = page.updates.find(manifest.id); update != page.updates.end()) {
            ImGui::Text("可更新到 %s", update->second.version.c_str());
            if (!update->second.notes.empty()) ImGui::TextUnformatted(update->second.notes.c_str());
        }
        if (!mod.previous_version.empty()) ImGui::TextDisabled("上一版：%s", mod.previous_version.c_str());
        ImGui::TextDisabled("右键可回滚或管理更新源");
    }
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

void InstallModUpdate(ModsPage& page, ImGuiID anchor, const Update& update) {
    BeginTransferJob(page, anchor, "正在获取 MOD 更新清单…",
        [next = update, profile = page.game->profile](Store& store, const Store::TransferProgress& progress) {
            store.InstallUpdate(next, progress);
            JobResult result;
            result.local = ReadLocalMods(store, profile);
            result.erase_update = next.id;
            result.message = "已更新，下一次启动生效";
            return result;
        });
}

void DrawInstalledActions(ModsPage& page, const Installed& mod, ImGuiID update_anchor) {
    if (!mod.error.empty() || !ImGui::BeginPopupContextItem("mod_actions")) return;
    const auto id = mod.manifest.id;
    if (page.edit_id != id) {
        page.edit_id = id;
        page.edit_update_url.fill(0);
        const auto& url = mod.update_source;
        url.copy(page.edit_update_url.data(), page.edit_update_url.size() - 1);
    }

    ImGui::BeginDisabled(page.job.valid());
    if (!mod.previous_version.empty() && ImGui::MenuItem("回滚到上一版")) {
        Perform(page, [id](Store& store) { store.Rollback(id); }, "已回滚，下一次启动生效", true);
    }
    if (const auto update = page.updates.find(id);
        update != page.updates.end() && ImGui::MenuItem("安装更新")) {
        InstallModUpdate(page, update_anchor, update->second);
    }
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 20.0F);
    ImGui::InputTextWithHint("##update_source", "作者的 HTTPS 更新源",
                             page.edit_update_url.data(), page.edit_update_url.size());
    if (ImGui::Button("保存更新源")) {
        Perform(page, [id, url = std::string(page.edit_update_url.data())](Store& store) {
            store.SetUpdateSource(id, url);
        }, "更新源已保存", true);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::EndPopup();
}

void OpenModSettings(ModsPage& page, const Installed& row) {
    const auto& mod = row.manifest;
    ModSettingsWindow window;
    window.id = mod.id;
    window.version = mod.version;
    window.title = mod.name + " 设置###installed_mod_settings";
    window.saved = pal4::mods::ResolvePanelValues(mod.panel, row.settings);
    window.draft = window.saved;
    page.settings_window = std::move(window);
    ImGui::OpenPopup(page.settings_window->title.c_str());
}

void DrawModSettingsWindow(ModsPage& page) {
    if (!page.settings_window) return;
    auto& window = *page.settings_window;
    const auto mod = std::find_if(page.installed.begin(), page.installed.end(),
        [&](const auto& row) { return row.manifest.id == window.id; });
    const bool available = mod != page.installed.end() && mod->error.empty() &&
        mod->manifest.version == window.version && !mod->manifest.panel.empty();
    const bool saving = page.job.valid() && page.job_kind == JobKind::settings;
    const auto viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowSize({(std::min)(Px(600.0F), viewport->WorkSize.x * 0.92F),
                              (std::min)(Px(530.0F), viewport->WorkSize.y * 0.88F)}, ImGuiCond_Appearing);

    bool open = true;
    if (ImGui::BeginPopupModal(window.title.c_str(), &open)) {
        const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetTextLineHeightWithSpacing();
        if (ImGui::BeginChild("settings_fields", {0, -footer}, ImGuiChildFlags_Borders)) {
            if (available) {
                ImGui::BeginDisabled(saving);
                pal4::mods::DrawModPanel(mod->manifest.panel, window.draft, window.panel, BrowseModSettingFile);
                ImGui::EndDisabled();
            } else {
                ImGui::TextWrapped("MOD 版本已变化，请重新打开设置。");
            }
        }
        ImGui::EndChild();

        ImGui::BeginDisabled(!available || page.job.valid() || window.draft == window.saved);
        if (ImGui::Button("保存设置")) {
            const bool started = BeginJob(page, JobKind::settings, nullptr,
                [id = window.id, draft = window.draft, profile = page.game->profile](Store& store) {
                    store.WriteSettings(id, draft, true);
                    JobResult result;
                    result.local = ReadLocalMods(store, profile);
                    result.message = "设置已保存，下次启动生效。";
                    return result;
                });
            window.feedback = started ? "正在保存设置…" : page.message;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("关闭")) ImGui::CloseCurrentPopup();
        if (!window.feedback.empty()) ImGui::TextWrapped("%s", window.feedback.c_str());
        ImGui::EndPopup();
    }
    if (!open || !ImGui::IsPopupOpen(window.title.c_str())) page.settings_window.reset();
}

void OpenModSupport(ModsPage& page, const Installed& row) {
    const Store store(page.executable.parent_path());
    const auto load_section = [&](const std::optional<ModSupport>& action) -> std::optional<ModSupportSection> {
        if (!action) return std::nullopt;
        ModSupportSection section{*action, {}};
        if (!action->image.empty()) {
            try {
                section.image = LoadModSupportImage(
                    store.ReadSupportImage(row.manifest.id, row.manifest.version, action->image));
            } catch (const std::exception&) {
                // Keep the author's text and links available when an image is damaged.
            }
        }
        return section;
    };
    const char* title = row.manifest.feedback ? (row.manifest.sponsor ? "MOD 反馈与赞助" : "MOD 反馈") : "MOD 赞助";
    page.support_window = ModSupportWindow{std::string(title) + "###installed_mod_support", row.manifest.name,
        load_section(row.manifest.feedback), load_section(row.manifest.sponsor)};
    ImGui::OpenPopup(page.support_window->title.c_str());
}

void DrawSupportSection(const char* title, const char* link_label, const ModSupportSection& section) {
    ImGui::SeparatorText(title);
    if (!section.action.description.empty()) {
        ImGui::TextWrapped("%s", section.action.description.c_str());
    }
    if (!section.action.url.empty()) {
        ImGui::TextLinkOpenURL(link_label, section.action.url.c_str());
    }
    if (section.image.texture) {
        const float width = static_cast<float>(section.image.width);
        const float height = static_cast<float>(section.image.height);
        const float display_width = (std::min)(Px(232.0F), ImGui::GetContentRegionAvail().x);
        if (display_width > 0.0F) {
            const float scale = (std::min)(display_width / width, Px(214.0F) / height);
            ImGui::Image(section.image.texture.get(), {width * scale, height * scale});
        }
    } else if (!section.action.image.empty()) {
        ImGui::TextDisabled("无法显示此图片。");
    }
}

void DrawModSupportWindow(ModsPage& page) {
    if (!page.support_window) return;
    auto& window = *page.support_window;
    const auto viewport = ImGui::GetMainViewport();
    const bool has_image = (window.feedback && window.feedback->image.texture) ||
        (window.sponsor && window.sponsor->image.texture);
    ImGui::SetNextWindowSize({(std::min)(Px(490.0F), viewport->WorkSize.x * 0.92F),
                              (std::min)(has_image ? Px(510.0F) : Px(280.0F), viewport->WorkSize.y * 0.88F)},
                             ImGuiCond_Appearing);
    bool open = true;
    if (ImGui::BeginPopupModal(window.title.c_str(), &open)) {
        ImGui::TextWrapped("%s", window.name.c_str());
        if (ImGui::BeginChild("support_details", {0, -ImGui::GetFrameHeightWithSpacing()}, ImGuiChildFlags_Borders)) {
            if (window.feedback) DrawSupportSection("反馈", "打开反馈链接", *window.feedback);
            if (window.sponsor) DrawSupportSection("赞助", "打开赞助链接", *window.sponsor);
        }
        ImGui::EndChild();
        if (ImGui::Button("关闭")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        // The current frame still uses these textures after CloseCurrentPopup().
    } else if (!open || !ImGui::IsPopupOpen(window.title.c_str())) {
        page.support_window.reset();
    }
}

void RequestUninstall(ModsPage& page, const Installed& row) {
    if (!ConfirmModAction("卸载「" + row.manifest.name + "」？\n\n将删除该 MOD 的安装版本，保留设置。",
                          L"确认卸载 MOD")) return;
    BeginJob(page, JobKind::operation, "正在卸载 MOD…",
        [id = row.manifest.id, profile = page.game->profile](Store& store) {
            store.Uninstall(id);
            JobResult result;
            result.local = ReadLocalMods(store, profile);
            result.erase_update = id;
            result.message = "MOD 已卸载，设置已保留。";
            return result;
        });
}

void DrawInstalled(ModsPage& page) {
    std::optional<std::pair<std::string, bool>> change;
    const char* change_message = nullptr;
    std::optional<std::pair<std::string, int>> move;
    const Installed* settings_target = nullptr;
    const Installed* support_target = nullptr;
    const Installed* uninstall_target = nullptr;
    if (page.installed.empty()) {
        ImGui::TextDisabled("还没有安装 MOD");
        DrawModSettingsWindow(page);
        DrawModSupportWindow(page);
        return;
    }
    if (ImGui::BeginTable("installed_mods", 8, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
        const auto& style = ImGui::GetStyle();
        const float update_button_size = ImGui::GetFrameHeight();
        const float version_width = ImGui::GetFontSize() * 4.8F +
            (page.updates.empty() ? 0.0F : style.ItemInnerSpacing.x + update_button_size);
        ImGui::TableSetupColumn("MOD", ImGuiTableColumnFlags_WidthStretch, 1.5F);
        ImGui::TableSetupColumn("版本", ImGuiTableColumnFlags_WidthFixed, version_width);
        ImGui::TableSetupColumn("操作", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("作者", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("下次启动");
        ImGui::TableSetupColumn("上次启动");
        ImGui::TableSetupColumn("优先级", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("大小", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 6.0F);
        ImGui::TableHeadersRow();
        for (std::size_t index = 0; index < page.installed.size(); ++index) {
            const auto& row = page.installed[index];
            const auto& mod = row.manifest;
            ImGui::PushID(mod.id.c_str());
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            const auto incompatible = CompatibilityMessage(page, mod);
            const auto& unavailable = incompatible.empty() ? row.dependency_issue : incompatible;
            bool enabled = row.enabled;
            ImGui::BeginDisabled(page.status.safe_next_launch || page.job.valid() || !row.error.empty() ||
                (!unavailable.empty() && !enabled));
            if (ImGui::Checkbox("##enabled", &enabled)) {
                change.emplace(mod.id, enabled);
                if (!enabled) change_message = "MOD 已停用，下一次启动生效";
                else if (mod.feature == "widescreen") change_message = "已选择此宽屏 MOD，下一次启动生效";
                else change_message = "MOD 已启用，D3D9 宿主已就绪，下一次启动生效";
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                if (!unavailable.empty()) ImGui::SetTooltip("%s", unavailable.c_str());
                else if (mod.feature == "widescreen") {
                    ImGui::SetTooltip("启用此宽屏 MOD 会停用其他宽屏 MOD，下一次启动生效。");
                }
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::Selectable(mod.name.c_str(), false);
            if (row.error.empty() && ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Menu, false)) {
                ImGui::OpenPopup("mod_actions");
            }
            DrawInstalledInfoTooltip(page, row, incompatible);
            const auto update_anchor = ImGui::GetID("##installed_update_status");
            DrawInstalledActions(page, row, update_anchor);
            ImGui::TableSetColumnIndex(1);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(mod.version.c_str());
            if (const auto update = page.updates.find(mod.id); row.error.empty() && update != page.updates.end()) {
                ImGui::SameLine(0.0F, style.ItemInnerSpacing.x);
                ImGui::BeginDisabled(page.job.valid());
                if (DrawUpdateArrowButton("##update", update_button_size)) {
                    InstallModUpdate(page, update_anchor, update->second);
                }
                ImGui::EndDisabled();
                ImGui::SetItemTooltip("更新到 %s", update->second.version.c_str());
            }
            DrawInstallFeedback(page, update_anchor);
            ImGui::TableSetColumnIndex(2);
            ImGui::BeginDisabled(page.job.valid());
            if (row.error.empty() && !mod.panel.empty()) {
                if (ImGui::SmallButton("设置")) settings_target = &row;
                ImGui::SameLine();
            }
            if (row.error.empty() && (mod.feedback || mod.sponsor)) {
                if (ImGui::SmallButton(mod.feedback ? "反馈" : "赞助")) support_target = &row;
                ImGui::SameLine();
            }
            if (ImGui::SmallButton("卸载")) uninstall_target = &row;
            ImGui::EndDisabled();
            ImGui::TableSetColumnIndex(3);
            DrawAuthor(mod.author, mod.homepage);
            ImGui::TableSetColumnIndex(4);
            if (!row.error.empty()) ImGui::TextUnformatted("损坏");
            else if (!incompatible.empty()) ImGui::TextUnformatted("不兼容");
            else if (!row.dependency_issue.empty()) ImGui::TextUnformatted("依赖未满足");
            else ImGui::TextUnformatted(enabled ? "启用" : "停用");
            ImGui::TableSetColumnIndex(5);
            const auto outcome = ModBootStatus(page, mod);
            ImGui::TextUnformatted(outcome.c_str());
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("配置已启用表示宿主识别到设置。DLL 已注册表示入口注册成功。");
            }
            ImGui::TableSetColumnIndex(6);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0F, 0.0F));
            std::string up;
            if (index > 0 && row.enabled && page.installed[index - 1].enabled) {
                up = pal4::mods::PriorityOrderError(mod, page.installed[index - 1].manifest);
            }
            ImGui::BeginDisabled(page.job.valid() || index == 0 || !up.empty());
            if (ImGui::ArrowButton("##move_up", ImGuiDir_Up)) move.emplace(mod.id, -1);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", up.empty() ? "上移" : up.c_str());
            }
            ImGui::EndDisabled();
            ImGui::SameLine(0.0F, ImGui::GetStyle().ItemInnerSpacing.x);
            std::string down;
            if (index + 1 < page.installed.size() && row.enabled && page.installed[index + 1].enabled) {
                down = pal4::mods::PriorityOrderError(page.installed[index + 1].manifest, mod);
            }
            ImGui::BeginDisabled(page.job.valid() || index + 1 == page.installed.size() || !down.empty());
            if (ImGui::ArrowButton("##move_down", ImGuiDir_Down)) move.emplace(mod.id, 1);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", down.empty() ? "下移" : down.c_str());
            }
            ImGui::EndDisabled();
            ImGui::PopStyleVar();
            ImGui::TableSetColumnIndex(7);
            std::optional<std::uint64_t> bytes;
            if (row.error.empty()) {
                bytes = 0;
                for (const auto& file : mod.files) *bytes += file.size;
            }
            DrawFileSize(bytes);
            ImGui::SetItemTooltip("当前安装版本的 MOD 文件总大小（不含历史版本与设置）");
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (settings_target) OpenModSettings(page, *settings_target);
    if (support_target) OpenModSupport(page, *support_target);
    if (uninstall_target) RequestUninstall(page, *uninstall_target);
    DrawModSettingsWindow(page);
    DrawModSupportWindow(page);
    if (change) {
        Perform(page, [request = std::move(*change)](Store& store) {
            store.SetEnabled(request.first, request.second);
        }, change_message);
    }
    if (move) {
        Perform(page, [request = std::move(*move)](Store& store) {
            store.Move(request.first, request.second);
        }, "优先级已更新");
    }
}

void DrawResources(ModsPage& page) {
    ImGui::InputTextWithHint("##resource_query", "按资源路径查找当前 MOD 提供者",
                             page.resource_query.data(), page.resource_query.size());
    const auto query = ResourceKey(page.resource_query.data());
    ImGui::TextDisabled("%s", query.empty() ? "显示以下次启动优先级计算的重叠资源"
                                           : "显示匹配路径及其下次启动提供者");
    if (ImGui::BeginTable("mod_resources", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn("资源路径", ImGuiTableColumnFlags_WidthStretch, 2.0F);
        ImGui::TableSetupColumn("提供者", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("其他覆盖", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        std::size_t shown = 0;
        for (const auto& [key, provider] : page.resources) {
            if (query.empty() ? provider.alternatives == 0 : key.find(query) == std::string::npos) continue;
            if (++shown > 100) break;
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextWrapped("%s", provider.path.c_str());
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(provider.name.c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::Text("%d", provider.alternatives);
        }
        ImGui::EndTable();
        if (!shown) ImGui::TextDisabled("没有匹配的资源");
        if (shown > 100) ImGui::TextDisabled("仅显示前 100 项，请缩小搜索范围");
    }
}

}  // namespace

void ReleaseModSupportWindow() {
    ModPageState().support_window.reset();
}

void DrawModsPage(std::filesystem::path& game_exe, bool& open_official_catalog) {
    auto& page = ModPageState();
    try {
        CollectJob(page, game_exe);
        page.feeds.Poll(page.installed, page.updates);
        DrawGlobalModsToggle(page, game_exe);
        ImGui::BeginDisabled(page.job.valid());
        if (ImGui::Button("选择游戏目录")) {
            const auto directory = BrowseGameDirectory();
            if (!directory.empty()) SelectGameDirectory(page, directory);
        }
        ImGui::SameLine();
        if (ImGui::Button("选择游戏程序")) {
            const auto picked = BrowseFile(L"游戏程序 (*.exe)\0*.exe\0");
            if (!picked.empty()) {
                if (pal4::mods::HasGameResources(picked.parent_path())) {
                    game_exe = picked;
                } else {
                    page.message = "这里没有原版游戏资源。请选择实际游戏目录中的程序。";
                }
            }
        }
        ImGui::EndDisabled();
        const auto& target = game_exe;
        if (page.executable != target && !page.job.valid()) {
            auto feeds = std::move(page.feeds);
            feeds.Reset();
            page = ModsPage{};
            page.feeds = std::move(feeds);
            page.executable = target;
            if (!target.empty()) ReadGame(page);
        }
        if (!target.empty()) {
            ImGui::SameLine();
            const auto path = target.u8string();
            ImGui::TextWrapped("%s", reinterpret_cast<const char*>(path.c_str()));
        }
        if (page.executable.empty()) {
            ImGui::TextWrapped("%s", page.message.empty() ? "请选择含 gamedata 的原版游戏目录。" : page.message.c_str());
            return;
        }
        if (!page.game) {
            if (!page.message.empty()) ImGui::TextWrapped("%s", page.message.c_str());
            if (!page.job.valid() && ImGui::Button("重试读取 MOD")) ReadGame(page);
            return;
        }
        if (!page.game->profile) {
            ImGui::TextWrapped("%s", page.game->found
                ? "游戏程序的文件指纹与原版 RW 1.1 不符。请选择该版本的游戏程序。"
                : "请选择存在的原版 RW 1.1 游戏程序。");
            if (!page.message.empty()) ImGui::TextWrapped("%s", page.message.c_str());
            return;
        }
        DrawInstallActions(page);
        if (!page.message.empty()) ImGui::TextWrapped("%s", page.message.c_str());
        ImGui::Separator();
        if (ImGui::BeginTabBar("mods_tabs")) {
            if (ImGui::BeginTabItem("已安装")) {
                DrawInstalled(page);
                ImGui::EndTabItem();
            }
            const auto catalog_flags = open_official_catalog ? ImGuiTabItemFlags_SetSelected : 0;
            if (ImGui::BeginTabItem("官方目录", nullptr, catalog_flags)) {
                open_official_catalog = false;
                DrawOfficialCatalog(page);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("其他来源")) {
                DrawOtherSources(page);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("资源覆盖")) {
                DrawResources(page);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        if (!page.settings_window && !page.job.valid() && Clock::now() >= page.check_after &&
            std::any_of(page.installed.begin(), page.installed.end(),
                [](const Installed& mod) { return mod.error.empty() && !mod.update_source.empty(); })) {
            CheckUpdates(page);
        }
        if (!page.settings_window && !page.job.valid()) PollHostStatus(page);
    } catch (const std::exception& error) {
        ImGui::TextWrapped("%s", error.what());
    }
}

}  // namespace pal4::inject::launcher
