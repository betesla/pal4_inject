#include "launcher_mods_page.h"
#include "hd_resolution.h"
#include "catalog_groups.h"
#include "mod_feed_refresh.h"
#include "bundled_mods.h"
#include "imgui_host.h"
#include "mod_batch.h"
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
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include <windows.h>
#include <commdlg.h>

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
using pal4::mods::EnablePlan;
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

enum class JobKind { operation, initialize, official_catalog, host_status, settings };

struct JobResult {
    std::optional<std::vector<CatalogEntry>> preview;
    std::optional<std::vector<CatalogEntry>> catalog;
    std::vector<std::string> catalog_warnings;
    std::optional<CatalogEntry> source;
    std::optional<LocalMods> local;
    std::optional<GameFile> game;
    std::optional<HostStatus> status;
    std::optional<InstallReview> review;
    std::vector<std::string> erase_updates;
    std::string message;
    std::string error;
    std::string enable_after_install;
    std::string enabled_id;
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

enum class BatchKind { none, install, update };

struct DependencyQuestion {
    CatalogEntry entry;
    std::promise<bool> response;
};

struct TransferState {
    std::shared_ptr<DependencyQuestion> question;
    std::string dependency;
    std::string subject;
    std::mutex mutex;
    std::optional<TransferStatus> status;
    std::shared_ptr<TransferControl> control;
    BatchKind batch = BatchKind::none;
};

struct InstallFeedback {
    ImGuiID anchor;
    std::string message;
};

std::filesystem::path ManagerFolder();

struct ModsPage;

struct PendingConfirm {
    std::string title;
    std::string message;
    std::string confirm_label = "确认";
    std::string cancel_label = "取消";
    std::function<void(ModsPage&)> on_confirm;
    std::function<void(ModsPage&)> on_cancel;
};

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
    std::string reveal_catalog_id;
    bool request_official_catalog = false;
    std::string pending_enable;
    bool request_hd_resolution = false;
    std::optional<PendingConfirm> confirm;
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

void AskConfirm(ModsPage& page, std::string title, std::string message,
                std::function<void(ModsPage&)> on_confirm,
                std::function<void(ModsPage&)> on_cancel = {},
                std::string confirm_label = "确认", std::string cancel_label = "取消") {
    page.confirm = PendingConfirm{std::move(title), std::move(message),
        std::move(confirm_label), std::move(cancel_label),
        std::move(on_confirm), std::move(on_cancel)};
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
            !mod.conflict_issue.empty() || !pal4::mods::IsCompatible(manifest, profile->id)) {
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
bool BeginJob(ModsPage& page, JobKind kind, const char* progress,
              std::shared_ptr<pal4::inject::update::Transport> transport, Action action) {
    if (page.executable.empty()) return false;
    return StartJob(page, kind, progress,
        [executable = page.executable, transport = std::move(transport), action = std::move(action)]() mutable {
            auto store = Store::ForGame(executable, ManagerFolder(), std::move(transport));
            return action(store);
        });
}

template<class Action>
bool BeginJob(ModsPage& page, JobKind kind, const char* progress, Action action) {
    return BeginJob(page, kind, progress, std::shared_ptr<pal4::inject::update::Transport>{},
        std::move(action));
}

// Store::TransferProgress that also honors pause / skip / cancel at phase
// boundaries. Downloads are interrupted by the transport itself; the
// remaining phases only check between steps.
void ConfigureUpdateHooks(Store& store, const std::shared_ptr<TransferState>& state) {
    store.SetUpdateHooks({
        [state](const CatalogEntry& entry) {
            auto question = std::make_shared<DependencyQuestion>();
            question->entry = entry;
            auto answer = question->response.get_future();
            {
                std::scoped_lock lock(state->mutex);
                state->question = question;
            }
            // Never wait with the UI mutex held. Closing the manager cancels the worker.
            while (answer.wait_for(std::chrono::milliseconds(100)) != std::future_status::ready)
                state->control->Checkpoint();
            return answer.get();
        },
        [state](const std::string& id) {
            std::scoped_lock lock(state->mutex);
            state->dependency = id;
        }
    });
}

Store::TransferProgress TransferReporter(const std::shared_ptr<TransferState>& state) {
    return [state](Store::TransferPhase phase, std::uint64_t downloaded, std::uint64_t total) {
        {
            std::scoped_lock lock(state->mutex);
            state->status = TransferStatus{phase, downloaded, total};
        }
        if (phase != Store::TransferPhase::downloading) state->control->Checkpoint();
    };
}

template<class Action>
void BeginTransferJob(ModsPage& page, ImGuiID anchor, const char* message, Action action) {
    auto state = std::make_shared<TransferState>();
    state->control = std::make_shared<TransferControl>();
    const auto transport = std::shared_ptr<pal4::inject::update::Transport>(state->control);
    const bool started = BeginJob(page, JobKind::operation, nullptr, transport,
        [state, action = std::move(action)](Store& store) {
            try {
                ConfigureUpdateHooks(store, state);
                return action(store, TransferReporter(state), *state->control);
            } catch (const TransferCancelled&) {
                JobResult result;
                result.message = "已取消安装";
                return result;
            } catch (const TransferSkipped&) {
                JobResult result;
                result.message = "已跳过此 MOD";
                return result;
            }
        });
    if (started) {
        page.transfer = std::move(state);
        page.install_feedback = InstallFeedback{anchor, message};
        page.message.clear();
    }
}

template<class Action>
void Perform(ModsPage& page, Action action, std::string success, bool recheck_updates = false,
             std::string enabled_id = {}) {
    BeginJob(page, JobKind::operation, "正在保存 MOD 更改…",
        [action = std::move(action), profile = page.game->profile,
         success = std::move(success), recheck_updates, enabled_id = std::move(enabled_id)](Store& store) {
            action(store);
            JobResult result;
            result.local = ReadLocalMods(store, profile);
            result.message = success;
            result.recheck_updates = recheck_updates;
            result.enabled_id = enabled_id;
            return result;
        });
}

void CollectJob(ModsPage& page, const std::filesystem::path& target, const GameDisplayConfig& display) {
    if (page.transfer && !page.confirm && !page.transfer->control->Cancelling()) {
        std::shared_ptr<DependencyQuestion> question;
        {
            std::scoped_lock lock(page.transfer->mutex);
            question = std::exchange(page.transfer->question, nullptr);
        }
        if (question) {
            const auto& dep = question->entry;
            auto prompt = "新版需要安装 " + dep.name + "（" + dep.id + "）\n作者：" + dep.author +
                "\n来源：" + dep.update_url + "\n" +
                (dep.public_key.empty() ? "该内容包未签名。" : "作者公钥：" + dep.public_key) +
                "\n仅在信任此来源时继续。取消会保留当前版本。";
            AskConfirm(page, "确认新增依赖", std::move(prompt),
                [question](ModsPage&) { question->response.set_value(true); },
                [question](ModsPage&) { question->response.set_value(false); }, "信任并安装");
        }
    }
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
    if (result.game) page.game = result.game;
    if (result.status) page.status = std::move(*result.status);
    if (result.local) {
        page.installed = std::move(result.local->installed);
        // A merged release can remove several former dependencies at once.
        std::erase_if(page.updates, [&](const auto& item) {
            return std::none_of(page.installed.begin(), page.installed.end(),
                [&](const auto& row) { return row.manifest.id == item.first; });
        });
        page.resources = std::move(result.local->resources);
        page.edit_id.clear();
    }
    if (result.preview) page.official.entries = std::move(result.preview);
    for (const auto& id : result.erase_updates) page.updates.erase(id);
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
        const bool feedback = install_finished;
        auto review = std::move(*result.review);
        auto prompt = review.prompt;
        const auto profile = page.game->profile;
        AskConfirm(page, "确认 MOD 作者", std::move(prompt),
            [anchor, profile, review = std::move(review)](ModsPage& page) {
                BeginTransferJob(page, anchor, "正在准备安装…",
                    [review, profile](Store& store, const Store::TransferProgress& progress, TransferControl&) {
                        review.install(store, progress);
                        JobResult installed;
                        installed.local = ReadLocalMods(store, profile);
                        installed.message = review.success;
                        installed.recheck_updates = true;
                        return installed;
                    });
            },
            [feedback, anchor](ModsPage& page) {
                if (feedback && page.install_feedback && page.install_feedback->anchor == anchor)
                    page.install_feedback->message = "已取消安装";
                else page.message = "已取消安装";
            });
    }
    if (!result.enable_after_install.empty()) {
        page.pending_enable = std::move(result.enable_after_install);
        if (page.install_feedback && page.install_feedback->anchor == 0) page.install_feedback.reset();
    }
    if (NeedsHdResolutionPrompt(result.enabled_id, display)) {
        AskConfirm(page, "高清化 MOD 分辨率设置", "需要将分辨率设置为16：9比例才能生效，是否跳转？",
            [](ModsPage& page) { page.request_hd_resolution = true; }, {}, "是", "否");
    }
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
                try {
                    store.ReadConflicts();
                } catch (const std::exception&) {
                    // Offline or registry unavailable: keep using the cached copy.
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
        (Store& store, const Store::TransferProgress& report, TransferControl&) {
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

void DrawTransferButtons(TransferState& state) {
    if (!state.control) return;
    auto& control = *state.control;
    if (control.Cancelling()) return;
    const bool paused = control.Paused();
    ImGui::PushID("##transfer_controls");
    if (paused) {
        if (ImGui::SmallButton("继续")) control.Resume();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("从已下载的进度继续");
    } else {
        if (ImGui::SmallButton("暂停")) control.Pause();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("暂停下载；继续时从已下载的部分恢复");
    }
    ImGui::SameLine();
    if (state.batch != BatchKind::none) {
        if (ImGui::SmallButton("跳过这个")) control.Skip();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("跳过当前 MOD，继续处理下一项");
        ImGui::SameLine();
    }
    if (ImGui::SmallButton("取消")) control.Cancel();
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(state.batch == BatchKind::update ? "停止批量更新，已更新的 MOD 会保留" :
                          state.batch == BatchKind::install ? "停止批量安装，已经装好的 MOD 会保留" :
                          "取消这次安装，不保留未完成的部分");
    }
    ImGui::PopID();
}

void DrawInstallFeedback(ModsPage& page, ImGuiID anchor) {
    if (!page.install_feedback || page.install_feedback->anchor != anchor) return;

    const auto state = page.transfer;
    std::optional<TransferStatus> transfer;
    std::string dependency;
    if (state) {
        std::scoped_lock lock(state->mutex);
        transfer = state->status;
        dependency = state->dependency;
    }
    if (transfer && state->batch == BatchKind::none && !state->subject.empty())
        ImGui::TextWrapped("%s", state->subject.c_str());
    if (!dependency.empty()) ImGui::TextWrapped("正在处理依赖：%s", dependency.c_str());
    if (!transfer) {
        ImGui::TextWrapped("%s", page.install_feedback->message.c_str());
        if (state && state->control) DrawTransferButtons(*state);
        return;
    }
    if (transfer->item_count > 0 && !transfer->item.empty()) {
        ImGui::TextWrapped(state->batch == BatchKind::update ? "正在更新 %zu/%zu：%s" : "正在安装 %zu/%zu：%s",
            transfer->item_index, transfer->item_count, transfer->item.c_str());
    }

    const bool paused = state && state->control && state->control->Paused();
    if (transfer->phase == Store::TransferPhase::downloading) {
        if (!transfer->total) {
            ImGui::TextWrapped("已下载 %s", FormatFileSize(transfer->downloaded).c_str());
        } else {
            const auto completed = std::min(transfer->downloaded, transfer->total);
            const double fraction = static_cast<double>(completed) / transfer->total;
            const auto percent = std::to_string(static_cast<int>(fraction * 100)) + "%";
            ImGui::ProgressBar(static_cast<float>(fraction), ImVec2(-1.0F, 0.0F), percent.c_str());
            ImGui::TextWrapped("%s / %s", FormatFileSize(completed).c_str(), FormatFileSize(transfer->total).c_str());
        }
        if (paused) ImGui::TextWrapped("已暂停下载，点击「继续」从已下载的进度恢复。");
    } else if (paused) {
        ImGui::TextWrapped("已请求暂停，当前步骤结束后停止；点击「继续」继续安装。");
    } else {
        switch (transfer->phase) {
        case Store::TransferPhase::verifying:
            ImGui::TextWrapped("正在校验…");
            break;
        case Store::TransferPhase::extracting:
            ImGui::TextWrapped("正在解压…");
            break;
        case Store::TransferPhase::installing:
            ImGui::TextWrapped("正在安装…");
            break;
        case Store::TransferPhase::downloading:
            break;
        }
    }
    // Once promotion starts a skip could only affect the next MOD.
    // Pausing during extraction can park the worker at the final checkpoint.
    if (state && state->control && (paused || transfer->phase != Store::TransferPhase::installing))
        DrawTransferButtons(*state);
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
        [entry, profile = page.game->profile](Store& store, const Store::TransferProgress& progress,
                                              TransferControl&) {
        JobResult result;
        if (!entry.public_key.empty() && store.PinnedKey(entry.id) != entry.public_key) {
            result.review = InstallReview{AuthorPrompt(entry.author + " · " + entry.name, entry.public_key),
                [entry](Store& target, const Store::TransferProgress& report) {
                    target.InstallFromCatalog(entry, true, report);
                }, "MOD 已安装，尚未启用。"};
        } else {
            store.InstallFromCatalog(entry, false, progress);
            result.local = ReadLocalMods(store, profile);
            result.message = "MOD 已安装，尚未启用。";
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

void DrawCatalogRow(ModsPage& page, const CatalogEntry& entry, bool show_project_link) {
    ImGui::PushID(entry.id.c_str());
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    const bool reveal = !page.reveal_catalog_id.empty() && entry.id == page.reveal_catalog_id;
    if (reveal) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.80F, 0.35F, 1.0F));
        ImGui::TextWrapped("%s", entry.name.c_str());
        ImGui::PopStyleColor();
        ImGui::SetScrollHereY(0.35F);
    } else {
        ImGui::TextWrapped("%s", entry.name.c_str());
    }
    DrawCatalogReleaseColumns(page, entry);
    if (show_project_link && ImGui::TableNextColumn() && CanOpenHomepage(entry.homepage)) {
        ImGui::TextLinkOpenURL("主页", entry.homepage.c_str());
    }
    if (ImGui::TableNextColumn()) DrawCatalogDescription(entry.description);
    ImGui::TableNextColumn();
    const auto installed = std::find_if(page.installed.cbegin(), page.installed.cend(),
        [&](const auto& mod) { return mod.manifest.id == entry.id; });

    const auto install_anchor = ImGui::GetID("##catalog_install_status");
    ImGui::BeginDisabled(page.job.valid());
    if (installed == page.installed.cend()) {
        if (ImGui::SmallButton("安装")) DownloadCatalogMod(page, install_anchor, entry);
        ImGui::SetItemTooltip("下载并安装，不会自动启用");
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

std::string BatchMessage(const ModBatchResult& result, bool updating) {
    const std::string verb = updating ? "更新" : "安装";
    std::string message;
    if (result.cancelled) message = "已取消批量" + verb + "：";
    message += "已" + verb + " " + std::to_string(result.completed.size()) + " 个 MOD";
    if (result.skipped) message += "，跳过 " + std::to_string(result.skipped) + " 个";
    if (!result.failures.empty()) message += "，失败 " + std::to_string(result.failures.size()) + " 个";
    if (result.remaining) message += "，剩余 " + std::to_string(result.remaining) + " 个未" + verb;
    message += "。";
    if (!result.completed.empty()) {
        message += updating ? "下次启动游戏时生效。" : "已安装的 MOD 不会自动启用，请在「已安装」中按需勾选。";
    }
    for (const auto& failure : result.failures) message += "\n• " + failure;
    return message;
}

template<class Item>
void BeginModBatch(ModsPage& page, ImGuiID anchor, std::vector<Item> items) {
    constexpr bool updating = std::is_same_v<Item, UpdateBatchItem>;
    auto state = std::make_shared<TransferState>();
    state->control = std::make_shared<TransferControl>();
    state->batch = updating ? BatchKind::update : BatchKind::install;
    const bool started = BeginJob(page, JobKind::operation, nullptr, state->control,
        [state, items = std::move(items), profile = page.game->profile](Store& store) {
            ConfigureUpdateHooks(store, state);
            auto batch = RunModBatch(items, store, *state->control,
                [&](const std::string& name, std::size_t index, std::size_t count, Store::TransferPhase phase,
                    std::uint64_t downloaded, std::uint64_t total) {
                    std::scoped_lock lock(state->mutex);
                    state->status = TransferStatus{phase, downloaded, total, name, index, count};
                });
            JobResult result;
            result.local = ReadLocalMods(store, profile);
            result.message = BatchMessage(batch, updating);
            if constexpr (updating) result.erase_updates = std::move(batch.completed);
            else result.recheck_updates = true;
            return result;
        });
    if (started) {
        page.transfer = std::move(state);
        page.install_feedback = InstallFeedback{anchor, updating ? "正在准备批量更新…" : "正在准备批量安装…"};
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
    prompt += "。\n\n"
        "注意：安装不等于启用。这里只下载并安装 MOD，不会自动启用其中任何一个；"
        "安装完成后请到「已安装」逐个勾选，启用后下一次启动游戏才生效。\n\n"
        "同时启用多个 MOD 可能互相冲突：例如两个 MOD 改了同一段游戏代码、覆盖同一个资源，或占用同一项独占功能。"
        "启用时管理器会检查清单里写明的冲突（conflicts、独占 claims 和重叠的 patch_ranges）、官方冲突登记"
        "（mod-catalog 分支的 conflicts.json）以及宽屏互斥，并拒绝冲突的组合；"
        "暂未纳入登记的冲突（例如替换了同一个界面素材或同一段过场）管理器看不出来，"
        "需要你自行判断；建议一次只启用一个新 MOD，进游戏确认后再加下一个。\n\n"
        "下载和安装可能耗时较久，期间请保持网络连接，不要关闭启动器；过程中可以暂停、跳过当前 MOD 或取消。\n\n";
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
    auto pending = std::make_shared<std::vector<CatalogBatchItem>>(std::move(items));
    AskConfirm(page, "确认批量安装 MOD", std::move(prompt),
        [anchor, pending](ModsPage& page) {
            BeginModBatch(page, anchor, std::move(*pending));
        },
        [](ModsPage& page) { page.message = "已取消安装"; });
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
            else ImGui::SetTooltip("依次下载并安装尚未安装的 %zu 个 MOD；安装后不会自动启用，可随时暂停或取消", pending);
        }
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("全部展开")) expand_all = true;
    ImGui::SameLine();
    if (ImGui::SmallButton("全部折叠")) expand_all = false;
    if (batch_anchor) DrawInstallFeedback(page, batch_anchor);

    // Only the official catalog has author-level actions. Other sources may
    // link to independent projects, even for the same author display name.
    const bool show_project_link = !batch_anchor;
    if (ImGui::BeginTable("mods", show_project_link ? 6 : 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn("MOD", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("版本", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 4.8F);
        ImGui::TableSetupColumn("大小", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 6.0F);
        if (show_project_link) {
            ImGui::TableSetupColumn("链接", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 3.0F);
        }
        ImGui::TableSetupColumn("说明", ImGuiTableColumnFlags_WidthStretch, 2.1F);
        ImGui::TableSetupColumn("状态 / 操作", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 8.2F);
        ImGui::TableHeadersRow();
        for (const auto& group : groups) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            if (expand_all) ImGui::SetNextItemOpen(*expand_all);
            else if ((page.reveal_author_source && group.entries.front() == author_source) ||
                (!page.reveal_catalog_id.empty() && std::any_of(group.entries.begin(), group.entries.end(),
                    [&](const CatalogEntry* entry) {
                        return entry && entry->id == page.reveal_catalog_id;
                    })))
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
                // The header spans all columns. Keep both actions clickable
                // in its full-width clip rect, even while the group is closed.
                ImGui::TablePushBackgroundChannel();
                const float gap = ImGui::GetStyle().ItemSpacing.x;
                const float install_x = header_max.x - button_width - gap;
                if (const auto* url = group.Homepage(); url && CanOpenHomepage(*url)) {
                    ImGui::SameLine();
                    ImGui::SetCursorScreenPos(ImVec2(install_x - gap - ImGui::CalcTextSize("作者主页").x, header_min.y));
                    ImGui::TextLinkOpenURL("作者主页", url->c_str());
                }
                ImGui::SameLine();
                ImGui::SetCursorScreenPos(ImVec2(install_x, header_min.y));
                ImGui::BeginDisabled(page.job.valid() || pending == 0);
                if (ImGui::SmallButton("安装全部")) {
                    const auto author = group.author.empty() ? std::string("未署名") : group.author;
                    InstallCatalogBatch(page, batch_anchor, group.entries, "「" + author + "」");
                }
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    if (pending == 0) ImGui::SetTooltip("该作者的 MOD 已全部安装");
                    else ImGui::SetTooltip("依次下载并安装该作者尚未安装的 %zu 个 MOD；安装后不会自动启用", pending);
                }
                ImGui::TablePopBackgroundChannel();
                ImGui::PopID();
            }
            if (!group_open) continue;

            for (const auto* entry : group.entries) {
                if (entry == author_source) ImGui::PushID("author_source");
                DrawCatalogRow(page, *entry, show_project_link);
                if (entry == author_source) ImGui::PopID();
            }
        }
        if (author_source) page.reveal_author_source = false;
        ImGui::EndTable();
    }
    if (!page.reveal_catalog_id.empty()) page.reveal_catalog_id.clear();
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

std::string FriendlyDependencyIssue(const ModsPage& page, const std::string& issue) {
    if (issue.empty()) return issue;
    std::vector<std::pair<std::string, std::string>> names;
    const auto collect = [&](const std::vector<CatalogEntry>& entries) {
        for (const auto& entry : entries) {
            if (!entry.name.empty() && entry.name != entry.id) names.emplace_back(entry.id, entry.name);
        }
    };
    if (page.official.entries) collect(*page.official.entries);
    collect(page.catalog);
    std::sort(names.begin(), names.end(), [](const auto& left, const auto& right) {
        return left.first.size() > right.first.size();
    });
    std::string result = issue;
    for (const auto& [id, name] : names) {
        if (id.empty()) continue;
        for (std::size_t pos = 0; (pos = result.find(id, pos)) != std::string::npos; pos += name.size())
            result.replace(pos, id.size(), name);
    }
    return result;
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
    if (!mod.dependency_issue.empty())
        ImGui::TextUnformatted(FriendlyDependencyIssue(page, mod.dependency_issue).c_str());
    if (!mod.conflict_issue.empty()) ImGui::TextUnformatted(mod.conflict_issue.c_str());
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

void InstallModUpdate(ModsPage& page, ImGuiID anchor, const Update& update, const std::string& name) {
    const auto message = "正在更新 " + name + " → " + update.version;
    BeginTransferJob(page, anchor, message.c_str(),
        [next = update, profile = page.game->profile](Store& store, const Store::TransferProgress& progress,
                                                      TransferControl&) {
            const auto applied = store.InstallUpdate(next, progress);
            JobResult result;
            result.local = ReadLocalMods(store, profile);
            for (const auto& item : applied) result.erase_updates.push_back(item.id);
            result.message = applied.size() > 1
                ? "已更新并补齐 " + std::to_string(applied.size() - 1) + " 项依赖，下一次启动生效"
                : "已更新，下一次启动生效";
            for (const auto& row : result.local->installed) {
                if (row.manifest.id != next.id || row.manifest.replaces.empty()) continue;
                for (const auto& other : result.local->installed) {
                    const auto& ids = row.manifest.replaces;
                    if (std::find(ids.begin(), ids.end(), other.manifest.id) != ids.end())
                        result.message += "；保留共享或未确认归属的资源包：" + other.manifest.name;
                }
            }
            return result;
        });
    if (page.transfer) page.transfer->subject = message;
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
        InstallModUpdate(page, update_anchor, update->second, mod.manifest.name);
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
    const auto id = row.manifest.id;
    const auto name = row.manifest.name;
    const auto profile = page.game->profile;
    AskConfirm(page, "确认卸载 MOD",
        "卸载「" + name + "」？\n\n将删除该 MOD 的安装版本，保留设置。",
        [id, profile](ModsPage& page) {
            BeginJob(page, JobKind::operation, "正在卸载 MOD…",
                [id, profile](Store& store) {
                    store.Uninstall(id);
                    JobResult result;
                    result.local = ReadLocalMods(store, profile);
                    result.erase_updates.push_back(id);
                    result.message = "MOD 已卸载，设置已保留。";
                    return result;
                });
        });
}

void RequestDisableAllMods(ModsPage& page, std::size_t enabled_count) {
    AskConfirm(page, "确认禁用全部 MOD",
        "禁用全部 " + std::to_string(enabled_count) + " 个已启用的 MOD？\n\n"
        "这只会取消启用状态：不会卸载任何 MOD，也不会删除设置、存档或已下载的文件。\n"
        "确认后下一次启动游戏将不加载任何 MOD（包括宽屏、手柄等官方增强）；"
        "需要时可以在「已安装」里单独重新勾选。",
        [](ModsPage& page) {
            Perform(page, [](Store& store) { store.DisableAll(); }, "已禁用全部 MOD，下一次启动生效。");
        },
        {}, "确认禁用", "取消");
}

const CatalogEntry* FindCatalogEntry(const ModsPage& page, const std::vector<CatalogEntry>& extra,
                                     const std::string& id) {
    if (page.official.entries) {
        const auto found = std::find_if(page.official.entries->begin(), page.official.entries->end(),
            [&](const CatalogEntry& entry) { return entry.id == id; });
        if (found != page.official.entries->end()) return &*found;
    }
    const auto cached = std::find_if(extra.begin(), extra.end(),
        [&](const CatalogEntry& entry) { return entry.id == id; });
    if (cached != extra.end()) return &*cached;
    const auto custom = std::find_if(page.catalog.begin(), page.catalog.end(),
        [&](const CatalogEntry& entry) { return entry.id == id; });
    return custom == page.catalog.end() ? nullptr : &*custom;
}

std::string MissingReasonSuffix(const std::string& detail) {
    const auto colon = detail.rfind("：");
    return colon == std::string::npos ? detail : detail.substr(colon + std::string("：").size());
}

void StartDependencyInstall(ModsPage& page, std::string target_id, std::vector<CatalogBatchItem> items) {
    const auto profile = page.game->profile;
    BeginTransferJob(page, 0, "正在下载依赖 MOD…",
        [target_id = std::move(target_id), items = std::move(items), profile]
        (Store& store, const Store::TransferProgress& progress, TransferControl&) {
            JobResult result;
            std::vector<std::string> failures;
            for (const auto& item : items) {
                try {
                    store.InstallFromCatalog(item.entry, item.trust_new_key, progress);
                } catch (const TransferCancelled&) {
                    throw;
                } catch (const TransferSkipped&) {
                    throw;
                } catch (const std::exception& error) {
                    const auto label = item.entry.name.empty() ? item.entry.id : item.entry.name;
                    failures.push_back(label + "：" + error.what());
                }
            }
            result.local = ReadLocalMods(store, profile);
            result.recheck_updates = true;
            if (!failures.empty()) {
                result.message = "依赖安装失败，未启用目标 MOD：";
                for (const auto& failure : failures) result.message += "\n• " + failure;
                return result;
            }
            try {
                const auto after = store.PlanEnable(target_id);
                if (!after.missing.empty()) {
                    result.message = "依赖已安装，但版本或来源仍不满足要求，目标 MOD 尚未启用：\n"
                        + after.missing.front().detail;
                    return result;
                }
            } catch (const std::exception& error) {
                result.message = std::string("依赖已安装，但无法继续启用目标 MOD：") + error.what();
                return result;
            }
            result.message = "依赖已安装";
            result.enable_after_install = target_id;
            return result;
        });
}

void RequestEnableMod(ModsPage& page, std::string mod_id, bool dependencies_just_installed = false) {
    std::string mod_name = mod_id;
    const auto mod_row = std::find_if(page.installed.begin(), page.installed.end(),
        [&](const Installed& item) { return item.manifest.id == mod_id; });
    if (mod_row != page.installed.end()) mod_name = mod_row->manifest.name;

    EnablePlan plan;
    try {
        plan = Store(page.executable.parent_path()).PlanEnable(mod_id);
    } catch (const std::exception& error) {
        page.message = error.what();
        return;
    }

    if (!plan.missing.empty()) {
        const Store store(page.executable.parent_path());
        std::vector<CatalogEntry> cached_entries;
        bool cached_loaded = false;
        const auto find_entry = [&](const std::string& id) -> const CatalogEntry* {
            if (const auto* found = FindCatalogEntry(page, cached_entries, id)) return found;
            if (!cached_loaded) {
                cached_loaded = true;
                try {
                    cached_entries = store.ReadCachedCatalog(kOfficialCatalogUrl);
                } catch (const std::exception&) {
                }
                return FindCatalogEntry(page, cached_entries, id);
            }
            return nullptr;
        };

        std::vector<CatalogBatchItem> downloads;
        std::vector<std::string> lines;
        std::vector<std::pair<std::string, std::string>> untrusted;
        bool unresolved = false;
        for (const auto& item : plan.missing) {
            const auto* entry = find_entry(item.id);
            const auto reason = MissingReasonSuffix(item.detail);
            if (!entry) {
                unresolved = true;
                if (item.name.empty() || item.name == item.id)
                    lines.push_back("- " + item.id + "：" + reason);
                else
                    lines.push_back("- " + item.name + "（" + item.id + "）：" + reason);
                continue;
            }
            const auto label = entry->name.empty() ? item.id : entry->name;
            std::string line = "- " + label + "（" + item.id;
            if (!entry->version.empty()) line += "，版本 " + entry->version;
            if (!entry->author.empty()) line += "，" + entry->author;
            line += "）";
            if (!reason.empty()) line += "：" + reason;
            lines.push_back(std::move(line));
            const bool trust = !entry->public_key.empty() && store.PinnedKey(item.id) != entry->public_key;
            downloads.push_back(CatalogBatchItem{*entry, trust});
            if (trust) {
                const auto who = entry->author.empty() ? std::string("未署名") : entry->author;
                const auto key_seen = std::any_of(untrusted.begin(), untrusted.end(),
                    [&](const auto& item_key) { return item_key.second == entry->public_key; });
                if (!key_seen) untrusted.emplace_back(who + " · " + label, entry->public_key);
            }
        }
        if (unresolved) {
            std::string prompt = "启用「" + mod_name + "」需要先安装或更新以下依赖：\n";
            for (const auto& line : lines) prompt += line + "\n";
            prompt += "\n部分依赖不在目录中或缺少下载来源，无法自动下载。请前往「官方目录」查看，"
                "或手动安装对应 MOD 后再启用。\n是否前往「官方目录」？";
            const auto first_id = plan.missing.front().id;
            const auto* first_entry = find_entry(first_id);
            const auto first_name = first_entry && !first_entry->name.empty()
                ? first_entry->name : plan.missing.front().name;
            AskConfirm(page, "需要先安装依赖", std::move(prompt),
                [mod_name, first_id, first_name](ModsPage& page) {
                    page.reveal_catalog_id = first_id;
                    page.request_official_catalog = true;
                    page.message = "启用「" + mod_name + "」前，请先安装或更新依赖「" +
                        first_name + "」。已转到官方目录。";
                },
                [](ModsPage& page) { page.message = "已取消启用，依赖尚未满足。"; });
            return;
        }
        std::string prompt = "启用「" + mod_name + "」需要先下载并安装以下依赖：\n";
        for (const auto& line : lines) prompt += line + "\n";
        if (!untrusted.empty()) {
            prompt += "\n以下依赖的作者公钥尚未确认，继续将信任这些公钥并允许其代码在游戏进程中执行：\n";
            for (const auto& [label, key] : untrusted) prompt += "- " + label + "：" + key + "\n";
            prompt += "\n请先向作者确认上述公钥，或取消后手动安装。\n";
        }
        prompt += "\n确认后将依次下载并安装依赖，完成后自动继续启用「" + mod_name + "」。"
            "下载过程中可暂停或取消。\n\n确认下载并启用吗？";
        auto pending = std::make_shared<std::vector<CatalogBatchItem>>(std::move(downloads));
        AskConfirm(page, "下载并启用依赖", std::move(prompt),
            [mod_id, pending](ModsPage& page) {
                StartDependencyInstall(page, mod_id, std::move(*pending));
            },
            [](ModsPage& page) { page.message = "已取消启用，依赖尚未安装。"; },
            "下载并启用", "取消");
        return;
    }

    const auto display_name = [&](const std::string& id) {
        const auto found = std::find_if(page.installed.begin(), page.installed.end(),
            [&](const Installed& item) { return item.manifest.id == id; });
        return found == page.installed.end() ? id : found->manifest.name;
    };
    std::vector<std::string> displaced;
    std::vector<std::string> dependencies;
    std::string prompt;
    if (!plan.disable.empty()) {
        prompt = "启用「" + mod_name + "」将停用以下与它冲突的 MOD：\n";
        for (const auto& item : plan.disable)
            prompt += "- " + item.name + "：" + item.detail + "\n";
        prompt += "\n确认后会取消上述 MOD 的启用，但不会卸载它们，也不会删除设置。\n";
    }
    if (!plan.enable.empty()) {
        if (!prompt.empty()) prompt += "\n";
        prompt += "还需要同时启用以下依赖 MOD：\n";
        for (const auto& id : plan.enable) prompt += "- " + display_name(id) + "\n";
    }
    for (const auto& item : plan.disable) displaced.push_back(item.name);
    for (const auto& id : plan.enable) dependencies.push_back(display_name(id));
    std::string success = "MOD 已启用";
    if (!dependencies.empty()) {
        success += "，同时启用依赖";
        for (std::size_t i = 0; i < dependencies.size(); ++i)
            success += (i ? "」、「" : "「") + dependencies[i];
        success += "」";
    }
    if (!displaced.empty()) {
        success += "，并停用";
        for (std::size_t i = 0; i < displaced.size(); ++i)
            success += (i ? "」、「" : "「") + displaced[i];
        success += "」";
    }
    success += "，下一次启动生效";
    auto enable = [mod_id, success = std::move(success)](ModsPage& page) {
        Perform(page, [mod_id](Store& store) { store.EnableWithPlan(mod_id); }, success, false, mod_id);
    };
    if (!prompt.empty()) {
        prompt += "\n这些变更从下一次启动游戏生效。\n\n确认继续吗？";
        AskConfirm(page, plan.disable.empty() ? "确认同时启用依赖" : "确认启用所选的 MOD",
            std::move(prompt),
            std::move(enable),
            [dependencies_just_installed](ModsPage& page) {
                page.message = dependencies_just_installed
                    ? "已取消启用；已下载的依赖会保留，可在「已安装」中手动启用。"
                    : "已取消启用，当前 MOD 保持不变。";
            });
    } else {
        enable(page);
    }
}

void DrawInstalled(ModsPage& page) {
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
    const auto batch_anchor = ImGui::GetID("##installed_update_all_status");
    const bool checking = page.feeds.Checking();
    ImGui::BeginDisabled(page.job.valid() || checking || page.updates.empty());
    if (ImGui::SmallButton("一键更新全部")) {
        auto items = PendingModUpdates(page.installed, page.updates);
        if (!items.empty()) BeginModBatch(page, batch_anchor, std::move(items));
        else CheckUpdates(page);
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        if (checking) ImGui::SetTooltip("正在检查更新，请稍候");
        else if (page.updates.empty()) ImGui::SetTooltip("暂无可更新的 MOD，可点击上方「检查 MOD 更新」重新检查");
        else ImGui::SetTooltip("更新 %zu 个 MOD 并补齐所需依赖（含未启用项），保留各主包的勾选和设置。", page.updates.size());
    }
    ImGui::SameLine();
    const auto enabled_count = std::count_if(page.installed.cbegin(), page.installed.cend(),
        [](const Installed& mod) { return mod.enabled; });
    ImGui::BeginDisabled(page.job.valid() || enabled_count == 0);
    if (ImGui::SmallButton("一键禁用全部") && enabled_count > 0) RequestDisableAllMods(page, enabled_count);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip(enabled_count == 0 ? "当前没有已启用的 MOD"
            : "取消全部 %zu 个已启用 MOD 的勾选；不会卸载 MOD，也不会删除设置", enabled_count);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("禁用不会卸载 MOD，也不影响设置和存档");
    DrawInstallFeedback(page, batch_anchor);
    const auto update_anchor = ImGui::GetID("##installed_update_status");
    DrawInstallFeedback(page, update_anchor);
    DrawInstallFeedback(page, 0);
    const auto& style = ImGui::GetStyle();
    const float font_size = ImGui::GetFontSize();
    const float row_height = ImGui::GetFrameHeight() + 2.0F * style.CellPadding.y;
    const float full_height = row_height * static_cast<float>(page.installed.size() + 1) + style.ScrollbarSize;
    const float table_height = std::min(full_height, std::max(ImGui::GetContentRegionAvail().y, row_height * 3.0F));
    const auto table_flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInner |
        ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY;
    if (ImGui::BeginTable("installed_mods", 8, table_flags, ImVec2(0.0F, table_height))) {
        // Let the name column grow without squeezing action buttons at high DPI.
        const auto fixed = ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize;
        const float update_button_size = ImGui::GetFrameHeight();
        const float version_width = font_size * 4.8F +
            (page.updates.empty() ? 0.0F : style.ItemInnerSpacing.x + update_button_size);
        ImGui::TableSetupColumn("MOD", ImGuiTableColumnFlags_WidthFixed, font_size * 13.0F);
        ImGui::TableSetupColumn("版本", fixed, version_width);
        ImGui::TableSetupColumn("操作", fixed);
        ImGui::TableSetupColumn("作者", fixed);
        ImGui::TableSetupColumn("下次启动", fixed);
        ImGui::TableSetupColumn("上次启动", fixed);
        ImGui::TableSetupColumn("优先级", fixed);
        ImGui::TableSetupColumn("大小", fixed, font_size * 6.0F);
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableHeadersRow();
        for (std::size_t index = 0; index < page.installed.size(); ++index) {
            const auto& row = page.installed[index];
            const auto& mod = row.manifest;
            ImGui::PushID(mod.id.c_str());
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            const auto incompatible = CompatibilityMessage(page, mod);
            bool enabled = row.enabled;
            ImGui::BeginDisabled(page.status.safe_next_launch || page.job.valid() || !row.error.empty() ||
                (!incompatible.empty() && !enabled));
            if (ImGui::Checkbox("##enabled", &enabled)) {
                if (!enabled) {
                    const auto mod_id = mod.id;
                    Perform(page, [mod_id](Store& store) { store.SetEnabled(mod_id, false); },
                        "MOD 已停用，下一次启动生效");
                } else {
                    RequestEnableMod(page, mod.id);
                }
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                if (!incompatible.empty()) ImGui::SetTooltip("%s", incompatible.c_str());
                else if (!row.dependency_issue.empty()) {
                    const auto issue = FriendlyDependencyIssue(page, row.dependency_issue);
                    ImGui::SetTooltip("%s%s", issue.c_str(), enabled ? "" :
                        "\n勾选时，未安装的依赖会先确认后一起下载并启用；已安装未启用的会一并启用。");
                } else if (!row.conflict_issue.empty()) {
                    ImGui::SetTooltip("%s\n取消勾选可停用它；要改用它，可取消勾选后重新勾选，"
                        "确认时会询问是否停用与它冲突的 MOD。", row.conflict_issue.c_str());
                } else if (mod.feature == "widescreen") {
                    ImGui::SetTooltip("同一时间只启用一个宽屏实现：启用时会先确认，再停用与它冲突的 MOD，下一次启动生效。");
                }
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::Selectable(mod.name.c_str(), false);
            if (row.error.empty() && ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Menu, false)) {
                ImGui::OpenPopup("mod_actions");
            }
            DrawInstalledInfoTooltip(page, row, incompatible);
            DrawInstalledActions(page, row, update_anchor);
            ImGui::TableSetColumnIndex(1);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(mod.version.c_str());
            if (const auto update = page.updates.find(mod.id); row.error.empty() && update != page.updates.end()) {
                ImGui::SameLine(0.0F, style.ItemInnerSpacing.x);
                ImGui::BeginDisabled(page.job.valid());
                if (DrawUpdateArrowButton("##update", update_button_size)) {
                    InstallModUpdate(page, update_anchor, update->second, mod.name);
                }
                ImGui::EndDisabled();
                ImGui::SetItemTooltip("更新到 %s", update->second.version.c_str());
            }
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
            else if (!row.conflict_issue.empty()) ImGui::TextUnformatted("冲突未加载");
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

constexpr const char* kConfirmPopupId = "###mod_confirm_dialog";

void DrawConfirmDialog(ModsPage& page) {
    if (!page.confirm) return;
    auto& dialog = *page.confirm;
    const auto viewport = ImGui::GetMainViewport();
    const float width = (std::min)(Px(520.0F), viewport->WorkSize.x * 0.84F);
    const float inner_width = (std::max)(Px(240.0F), width - ImGui::GetStyle().WindowPadding.x * 2.0F -
        ImGui::GetStyle().ScrollbarSize);
    const ImVec2 measured = ImGui::CalcTextSize(dialog.message.c_str(), nullptr, false, inner_width);
    const float max_body = (std::min)(Px(300.0F), viewport->WorkSize.y * 0.5F);
    const float body_height = (std::min)(measured.y + Px(12.0F) + ImGui::GetStyle().WindowPadding.y, max_body);
    if (!ImGui::IsPopupOpen(kConfirmPopupId)) ImGui::OpenPopup(kConfirmPopupId);
    ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + viewport->WorkSize.x * 0.5F,
        viewport->WorkPos.y + viewport->WorkSize.y * 0.44F), ImGuiCond_Appearing, ImVec2(0.5F, 0.5F));
    const std::string title = dialog.title + kConfirmPopupId;
    bool open = true;
    bool confirmed = false;
    bool cancelled = false;
    if (ImGui::BeginPopupModal(title.c_str(), &open,
            ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        if (ImGui::BeginChild("##confirm_message", ImVec2(width - ImGui::GetStyle().WindowPadding.x * 2.0F, body_height),
                ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground)) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + inner_width);
            ImGui::TextUnformatted(dialog.message.c_str());
            ImGui::PopTextWrapPos();
        }
        ImGui::EndChild();
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            cancelled = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        const float button_width = Px(92.0F);
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const float row_width = button_width * 2.0F + spacing;
        const float available = ImGui::GetContentRegionAvail().x;
        if (available > row_width) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (available - row_width));
        if (ImGui::Button(dialog.cancel_label.c_str(), ImVec2(button_width, 0.0F))) {
            cancelled = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(dialog.confirm_label.c_str(), ImVec2(button_width, 0.0F))) {
            confirmed = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (!open) cancelled = true;
    if (!confirmed && !cancelled) return;
    auto pending = std::move(*page.confirm);
    page.confirm.reset();
    auto& action = confirmed ? pending.on_confirm : pending.on_cancel;
    if (action) action(page);
}

}  // namespace

void ReleaseModsPage() {
    auto& page = ModPageState();
    // Closing the manager must also wake a paused worker before its future joins.
    if (page.transfer && page.transfer->control) page.transfer->control->Cancel();
    page.support_window.reset();
}

bool ModTransferRunning() {
    const auto& page = ModPageState();
    return page.transfer && page.job.valid() &&
        page.job.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
}

bool DrawModsPage(const std::filesystem::path& game_exe, bool& open_official_catalog, const GameDisplayConfig& display) {
    auto& page = ModPageState();
    if (page.request_official_catalog) {
        page.request_official_catalog = false;
        open_official_catalog = true;
    }
    try {
        CollectJob(page, game_exe, display);
        page.feeds.Poll(page.installed, page.updates);
        if (!page.pending_enable.empty() && !page.job.valid()) {
            auto id = std::exchange(page.pending_enable, std::string{});
            RequestEnableMod(page, std::move(id), true);
        }
        DrawGlobalModsToggle(page, game_exe);
        const auto& target = game_exe;
        if (page.executable != target && !page.job.valid()) {
            auto feeds = std::move(page.feeds);
            feeds.Reset();
            page = ModsPage{};
            page.feeds = std::move(feeds);
            page.executable = target;
            if (!target.empty()) ReadGame(page);
        }
        if (page.executable.empty()) {
            ImGui::TextWrapped("%s", page.message.empty() ? "请使用安装器将 PAL4Mods 安装到游戏目录。" : page.message.c_str());
            return false;
        }
        if (!page.game) {
            if (!page.message.empty()) ImGui::TextWrapped("%s", page.message.c_str());
            if (!page.job.valid() && ImGui::Button("重试读取 MOD")) ReadGame(page);
            return false;
        }
        if (!page.game->profile) {
            ImGui::TextWrapped("%s", page.game->found
                ? "游戏程序的文件指纹与原版 RW 1.1 不符，请用安装器修复。"
                : "缺少 PAL4.exe，请用安装器修复。");
            if (!page.message.empty()) ImGui::TextWrapped("%s", page.message.c_str());
            return false;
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
        DrawConfirmDialog(page);
    } catch (const std::exception& error) {
        ImGui::TextWrapped("%s", error.what());
    }
    return std::exchange(page.request_hd_resolution, false);
}

}  // namespace pal4::inject::launcher
