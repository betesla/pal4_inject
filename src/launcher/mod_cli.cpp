#include "mod_cli.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "../mods/catalog_urls.h"
#include "../mods/game_profile.h"
#include "../mods/panel.h"
#include "../mods/store.h"
#include "development_links.h"
#include "host_cli.h"
#include "update_client.h"
#include "update_installer.h"
#include "pal4inject/runtime_paths.h"
#include "pal4inject/types.h"
#include "pal4inject_build_info.h"

namespace pal4::inject::launcher {
namespace {

namespace fs = std::filesystem;
using Json = nlohmann::json;
using Args = std::span<const std::wstring_view>;

void PrintJson(const Json& document) {
    std::cout << document.dump(2) << '\n';
}

Json ReadSettingsFile(const fs::path& path) {
    if (fs::file_size(path) > 2 * 1024 * 1024) throw std::runtime_error("Settings JSON is too large.");
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Cannot read the settings JSON file.");
    return Json::parse(file);
}

Json ManifestJson(const mods::Manifest& mod) {
    Json files = Json::array();
    for (const auto& file : mod.files) {
        files.push_back({{"path", file.path}, {"size", file.size}, {"sha256", file.sha256}});
    }
    Json ranges = Json::array();
    for (const auto& patch : mod.patch_ranges) {
        ranges.push_back({{"build", patch.build}, {"rva", patch.rva}, {"size", patch.size}});
    }
    Json result = {{"id", mod.id}, {"name", mod.name}, {"version", mod.version},
        {"author", mod.author}, {"description", mod.description}, {"homepage", mod.homepage},
        {"kind", mod.kind}, {"feature", mod.feature}, {"entry", mod.entry},
        {"public_key", mod.public_key}, {"update_url", mod.update_url}, {"supports", mod.supports},
        {"conflicts", mod.conflicts}, {"claims", mod.claims}, {"patch_ranges", ranges},
        {"files", files}, {"panel", mod.panel}, {"default_enabled", mod.default_enabled}};
    if (mod.required_hooks) {
        auto hooks = Json::array();
        for (const auto hook : *mod.required_hooks) hooks.push_back(ToString(hook));
        result["required_hooks"] = std::move(hooks);
    }
    if (!mod.dependencies.empty()) {
        auto dependencies = Json::array();
        for (const auto& dependency : mod.dependencies) {
            Json item{{"id", dependency.id}, {"min_version", dependency.min_version}};
            if (dependency.order != mods::LoadOrder::unspecified) {
                item["load_order"] = dependency.order == mods::LoadOrder::before ? "before" : "after";
            }
            dependencies.push_back(std::move(item));
        }
        result["dependencies"] = std::move(dependencies);
    }
    const auto add_support = [&](const char* key, const std::optional<mods::ModSupport>& support) {
        if (!support) return;
        Json data = Json::object();
        if (!support->url.empty()) data["url"] = support->url;
        if (!support->description.empty()) data["description"] = support->description;
        if (!support->image.empty()) data["image"] = support->image;
        result[key] = std::move(data);
    };
    add_support("feedback", mod.feedback);
    add_support("sponsor", mod.sponsor);
    return result;
}

Json CatalogJson(const mods::CatalogEntry& item) {
    Json json{{"id", item.id}, {"name", item.name}, {"version", item.version},
        {"author", item.author}, {"description", item.description}, {"homepage", item.homepage},
        {"update_url", item.update_url}, {"public_key", item.public_key}};
    if (item.download_size) json["size"] = *item.download_size;
    return json;
}

Json UpdateJson(const mods::Update& item) {
    return {{"id", item.id}, {"version", item.version}, {"url", item.url},
        {"size", item.size}, {"sha256", item.sha256}, {"notes", item.notes}};
}

struct Trust {
    bool accept_all = false;
    std::string public_key;

    bool Approves(std::string_view key) const {
        if (!public_key.empty() && key != public_key) {
            throw std::runtime_error("The author public key differs from --trust-key.");
        }
        return !key.empty() && (accept_all || !public_key.empty());
    }
};

Trust TakeTrustOption(Args& args) {
    if (!args.empty() && args.back() == L"--trust") {
        args = args.first(args.size() - 1);
        return {true, {}};
    }
    if (args.size() >= 2 && args[args.size() - 2] == L"--trust-key") {
        const auto key = update::Utf8(args.back());
        if (key.size() != 128 || !std::all_of(key.begin(), key.end(), [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
            })) {
            throw std::runtime_error("--trust-key expects the 128-character lowercase author public key.");
        }
        args = args.first(args.size() - 2);
        return {false, key};
    }
    return {};
}

std::string ResourceKey(std::string_view path) {
    std::string key(path);
    for (auto& ch : key) {
        if (ch == '\\') ch = '/';
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    }
    return key;
}

bool RunStoreCommand(mods::Store& store, const fs::path& game_root, std::string_view build, Args args) {
    const auto command = args.front();
    args = args.subspan(1);
    if (command == L"list" && (args.empty() || (args.size() == 1 && args[0] == L"--json"))) {
        Json result = Json::array();
        for (const auto& mod : store.List()) {
            if (args.empty()) {
                std::cout << mod.manifest.id << ' ' << mod.manifest.version
                    << " enabled=" << mod.enabled << ' ' << mod.error;
                if (!mod.dependency_issue.empty()) {
                    std::cout << " dependency_issue=" << mod.dependency_issue;
                }
                if (!mod.conflict_issue.empty()) {
                    std::cout << " conflict_issue=" << mod.conflict_issue;
                }
                std::cout << '\n';
            } else {
                auto item = ManifestJson(mod.manifest);
                item["enabled"] = mod.enabled;
                item["previous_version"] = mod.previous_version;
                item["update_source"] = mod.update_source;
                item["error"] = mod.error;
                item["dependency_issue"] = mod.dependency_issue;
                item["conflict_issue"] = mod.conflict_issue;
                result.push_back(std::move(item));
            }
        }
        if (!args.empty()) PrintJson(result);
        return true;
    }
    if (command == L"inspect" && args.size() == 1) {
        PrintJson(ManifestJson(store.InspectPackage(fs::path(args[0]))));
        return true;
    }
    if (command == L"inspect-bundle" && args.size() == 1) {
        Json result = Json::array();
        for (const auto& manifest : store.InspectBundle(fs::path(args[0]))) {
            result.push_back(ManifestJson(manifest));
        }
        PrintJson(result);
        return true;
    }
    if (command == L"install" || command == L"import-bundle" ||
        command == L"install-source" || command == L"install-catalog") {
        const auto trust = TakeTrustOption(args);
        if (command == L"install" && args.size() == 1) {
            const fs::path zip(args[0]);
            if (trust.accept_all || !trust.public_key.empty()) {
                const auto manifest = store.InspectPackage(zip);
                if (trust.Approves(manifest.public_key)) {
                    store.InstallPackage(zip, mods::AuthorApproval{manifest.id, manifest.public_key});
                    return true;
                }
            }
            store.InstallPackage(zip);
            return true;
        }
        if (command == L"import-bundle" && args.size() == 1) {
            const fs::path zip(args[0]);
            std::vector<mods::AuthorApproval> approvals;
            if (trust.accept_all || !trust.public_key.empty()) {
                for (const auto& manifest : store.InspectBundle(zip)) {
                    if (trust.Approves(manifest.public_key)) approvals.push_back({manifest.id, manifest.public_key});
                }
            }
            store.InstallBundle(zip, approvals);
            return true;
        }
        if (command == L"install-source" && args.size() == 1) {
            const auto source = store.InspectSource(update::Utf8(args[0]));
            store.InstallFromCatalog(source, trust.Approves(source.public_key));
            return true;
        }
        if (command == L"install-catalog" && (args.size() == 1 || args.size() == 2)) {
            std::vector<std::string> warnings;
            const auto catalog = store.ReadCatalog(args.size() == 2
                ? update::Utf8(args[1]) : mods::kOfficialCatalogUrl, &warnings);
            for (const auto& warning : warnings) std::cerr << warning << '\n';
            const auto id = update::Utf8(args[0]);
            const auto found = std::find_if(catalog.begin(), catalog.end(),
                [&](const auto& item) { return item.id == id; });
            if (found == catalog.end()) throw std::runtime_error("MOD ID was not found in the catalog.");
            store.InstallFromCatalog(*found, trust.Approves(found->public_key));
            return true;
        }
        return false;
    }
    if (command == L"uninstall" && (args.size() == 1 || (args.size() == 2 && args[1] == L"--purge"))) {
        store.Uninstall(update::Utf8(args[0]), args.size() == 2);
        return true;
    }
    if ((command == L"enable" || command == L"disable") && args.size() == 1) {
        store.SetEnabled(update::Utf8(args[0]), command == L"enable");
        return true;
    }
    if (command == L"move" && args.size() == 2 && (args[1] == L"up" || args[1] == L"down")) {
        store.Move(update::Utf8(args[0]), args[1] == L"up" ? -1 : 1);
        return true;
    }
    if (command == L"rollback" && args.size() == 1) {
        store.Rollback(update::Utf8(args[0]));
        return true;
    }
    if ((command == L"settings" || command == L"panel") && args.size() == 1) {
        const auto id = update::Utf8(args[0]);
        for (const auto& item : store.List()) {
            if (item.manifest.id != id) continue;
            if (!item.error.empty()) throw std::runtime_error(item.error);
            PrintJson(command == L"panel" ? item.manifest.panel :
                mods::ResolvePanelValues(item.manifest.panel, item.settings));
            return true;
        }
        throw std::runtime_error("MOD is not installed.");
    }
    if ((command == L"set-settings" && args.size() == 2) ||
        (command == L"set-setting" && args.size() == 3)) {
        const auto id = update::Utf8(args[0]);
        Json changes = command == L"set-setting"
            ? Json{{update::Utf8(args[1]), Json::parse(update::Utf8(args[2]))}}
            : ReadSettingsFile(fs::path(args[1]));
        if (!changes.is_object()) throw std::runtime_error("Settings JSON must be an object.");
        store.WriteSettings(id, changes, true);
        return true;
    }
    if (command == L"set-source" && args.size() == 2) {
        store.SetUpdateSource(update::Utf8(args[0]), args[1] == L"--clear" ? "" : update::Utf8(args[1]));
        return true;
    }
    if (command == L"catalog" && args.size() <= 1) {
        Json result = Json::array();
        std::vector<std::string> warnings;
        const auto entries = store.ReadCatalog(args.empty() ? mods::kOfficialCatalogUrl : update::Utf8(args[0]), &warnings);
        for (const auto& warning : warnings) std::cerr << warning << '\n';
        for (const auto& item : entries) {
            result.push_back(CatalogJson(item));
        }
        PrintJson(result);
        return true;
    }
    if (command == L"conflicts" && args.empty()) {
        std::vector<std::string> warnings;
        const auto groups = store.ReadConflicts(&warnings);
        for (const auto& warning : warnings) std::cerr << warning << '\n';
        Json result = Json::array();
        for (const auto& group : groups) {
            result.push_back(Json{{"id", group.id}, {"mods", group.mods}, {"reason", group.reason}});
        }
        PrintJson(result);
        return true;
    }
    if (command == L"source" && args.size() == 1) {
        PrintJson(CatalogJson(store.InspectSource(update::Utf8(args[0]))));
        return true;
    }
    if ((command == L"check-update" && args.size() == 1) ||
        (command == L"update" && (args.size() == 1 || args.size() == 2))) {
        const auto available = store.CheckUpdate(update::Utf8(args[0]));
        if (command == L"check-update") {
            PrintJson(available ? UpdateJson(*available) : Json(nullptr));
        } else {
            if (!available) throw std::runtime_error("No MOD update is available.");
            if (args.size() == 2 && available->version != update::Utf8(args[1])) {
                throw std::runtime_error("The available update does not match the requested version.");
            }
            store.InstallUpdate(*available);
            PrintJson(UpdateJson(*available));
        }
        return true;
    }
    if (command == L"resources" && args.size() <= 1) {
        Json result = Json::array();
        if (!fs::exists(PackagedPayloadDirectory(game_root) / "disable-mods")) {
            const auto query = args.empty() ? "" : ResourceKey(update::Utf8(args[0]));
            std::map<std::string, Json, std::less<>> resources;
            for (const auto& installed : store.Active(build)) {
                for (const auto& file : installed.manifest.files) {
                    if (!file.path.starts_with("gamedata/")) continue;
                    const auto key = ResourceKey(file.path);
                    if (!query.empty() && key.find(query) == key.npos) continue;
                    auto& resource = resources[key];
                    const auto& id = installed.manifest.id;
                    if (resource.is_null()) {
                        resource = {{"path", file.path}, {"provider", id}, {"alternatives", Json::array()}};
                    } else {
                        resource["alternatives"].push_back(id);
                    }
                }
            }
            for (const auto& [key, item] : resources) result.push_back(item);
        }
        PrintJson(result);
        return true;
    }
    return false;
}

bool RunLauncherCommand(const fs::path& root, const fs::path& manager, Args args) {
    using namespace std::chrono_literals;
    const auto command = args.front();
    args = args.subspan(1);
    if (command == L"development" && args.empty()) {
        PrintJson({{"skill", kAuthorSkillUrl}, {"sdk", kAuthorSdkUrl},
            {"author_guide", kAuthorGuideUrl}, {"author_enrollment", kAuthorEnrollmentUrl},
            {"author_enrollment_gitee", kGiteeAuthorEnrollmentUrl},
            {"reference_source", kAuthorSdkUrl}, {"gitee_release", kAuthorMirrorUrl},
            {"mod_examples", kModExamplesUrl}, {"dream_trial", kDreamTrialExampleUrl},
            {"developer_bilibili", kDeveloperBilibiliUrl},
            {"qq_group", kSupportGroupUrl}, {"qq_group_number", kSupportGroupNumber}});
        return true;
    }
    const bool install = command == L"update-host" && args.size() <= 1;
    if (!install && (command != L"check-host-update" || !args.empty())) return false;
    if (install && (update::IsGameRunning(root) || update::IsGameRunning(manager))) {
        throw std::runtime_error("Close the game before updating the host.");
    }
    update::Client client(manager, kPal4InjectVersion);
    const auto discovery_deadline = std::chrono::steady_clock::now() + 60s;
    auto status = client.Snapshot();
    while (status.phase == update::Phase::checking) {
        if (std::chrono::steady_clock::now() >= discovery_deadline) throw std::runtime_error("Host update check timed out.");
        std::this_thread::sleep_for(100ms);
        status = client.Snapshot();
    }
    if (!install) {
        PrintJson(status.phase == update::Phase::available
            ? Json{{"version", status.version}, {"notes", status.notes}} : Json(nullptr));
        return true;
    }
    if (status.phase != update::Phase::available) throw std::runtime_error("No host update is available.");
    if (!args.empty() && status.version != update::Utf8(args[0])) {
        throw std::runtime_error("The available host update does not match the requested version.");
    }
    client.Download();
    const auto download_deadline = std::chrono::steady_clock::now() + 180s;
    for (;;) {
        status = client.Snapshot();
        if (status.phase == update::Phase::ready) {
            update::LaunchInstaller(manager, client.TakeReadyStage());
            PrintJson({{"version", status.version}, {"queued", true}});
            return true;
        }
        if (status.phase == update::Phase::waiting_for_game) throw std::runtime_error("Close the game before updating the host.");
        if (status.phase == update::Phase::failed) throw std::runtime_error(status.message);
        if (std::chrono::steady_clock::now() >= download_deadline) throw std::runtime_error("Host update download timed out.");
        std::this_thread::sleep_for(100ms);
    }
}

}  // namespace

void PrintModCliUsage() {
    std::cout
        << "Usage: cli mod <PAL4.exe> <command> [args]\n"
        << "       PAL4Mods.exe --mod-tool <PAL4.exe> <command> [args]\n"
        << "Packages:  list [--json] | inspect <zip> | inspect-bundle <zip>\n"
        << "           install <zip> [--trust|--trust-key <key>]\n"
        << "           import-bundle <zip> [--trust|--trust-key <key>]\n"
        << "           uninstall <id> [--purge] | enable <id> | disable <id> | move <id> up|down\n"
        << "Settings:  panel <id> | settings <id> | set-settings <id> <json-file>\n"
        << "           set-setting <id> <field> <json-value>\n"
        << "Sources:   catalog [url] | conflicts | source <url>\n"
        << "           install-source <url> [--trust|--trust-key <key>]\n"
        << "           install-catalog <id> [url] [--trust|--trust-key <key>]\n"
        << "           set-source <id> <url|--clear> | check-update <id>\n"
        << "           update <id> [expected-version] | rollback <id>\n"
        << "Game:      provision | install-proxy | launch [--wait] | boot-status | safe-mode on|off\n"
        << "           display | monitors | set-display <json-file> | resources [query]\n"
        << "           directory-status | tidy-directory | restore-directory\n"
        << "Host:      check-host-update | update-host [expected-version] | development\n";
}

int RunModCli(int argc, wchar_t* const* argv, const fs::path& manager_root) {
    if (argc == 1 && std::wstring_view(argv[0]) == L"--help") {
        PrintModCliUsage();
        return 0;
    }
    if (argc < 2) {
        PrintModCliUsage();
        return 2;
    }
    try {
        const auto executable = fs::absolute(fs::path(argv[0])).lexically_normal();
        std::vector<std::wstring_view> args;
        for (int index = 1; index < argc; ++index) args.emplace_back(argv[index]);
        if (RunHostCommand(executable, manager_root, args)) return 0;
        const auto root = executable.parent_path();
        if (RunLauncherCommand(root, manager_root, args)) return 0;
        const auto* profile = mods::IdentifyGame(executable);
        if (!profile) throw std::runtime_error("Unsupported PAL4 executable. Select the verified RW 1.1 executable.");
        auto store = mods::Store::ForGame(executable, manager_root);
        if (RunStoreCommand(store, root, profile->id, args)) return 0;
        std::cerr << "Unknown command or incorrect arguments: " << update::Utf8(args.front()) << '\n';
        return 2;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

}  // namespace pal4::inject::launcher
