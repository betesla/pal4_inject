#include "../src/mods/store.h"
#include "../src/mods/bounded_jobs.h"
#include "../src/mods/catalog_urls.h"
#include "../src/launcher/mod_batch.h"
#include "../src/launcher/update_client.h"
#include "../src/launcher/update_manifest.h"
#include "../src/mods/game_profile.h"
#include "../src/mods/panel.h"
#include "pal4inject/types.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include <windows.h>
#include <objbase.h>
#include <bcrypt.h>

namespace {

namespace fs = std::filesystem;
namespace mods = pal4::mods;
namespace updater = pal4::inject::update;
using Json = nlohmann::json;
using ZipFile = std::pair<std::string, std::string>;

void Check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename Fn> void Rejects(Fn fn, const char* message) {
    try { fn(); } catch (const std::exception&) { return; }
    throw std::runtime_error(message);
}

void Put(std::string& output, std::uint32_t value, int width) {
    for (int i = 0; i < width; ++i) {
        output.push_back(static_cast<char>(value & 255));
        value >>= 8;
    }
}

std::uint32_t Crc32(std::string_view data) {
    std::uint32_t value = 0xffffffffU;
    for (const unsigned char ch : data) {
        value ^= ch;
        for (int bit = 0; bit < 8; ++bit)
            value = (value >> 1) ^ ((value & 1) ? 0xedb88320U : 0);
    }
    return value ^ 0xffffffffU;
}

std::string Zip(const std::vector<ZipFile>& files) {
    std::string output, central;
    for (const auto& [name, bytes] : files) {
        const auto offset = static_cast<std::uint32_t>(output.size());
        const auto crc = Crc32(bytes);
        const auto size = static_cast<std::uint32_t>(bytes.size());
        std::string meta;
        Put(meta, 20, 2); Put(meta, 0, 2); Put(meta, 0, 2); Put(meta, 0, 4);
        Put(meta, crc, 4); Put(meta, size, 4); Put(meta, size, 4);
        Put(meta, static_cast<std::uint32_t>(name.size()), 2); Put(meta, 0, 2);
        Put(output, 0x04034b50, 4);
        output += meta + name + bytes;
        Put(central, 0x02014b50, 4); Put(central, 20, 2);
        central += meta;
        Put(central, 0, 2); Put(central, 0, 2); Put(central, 0, 2); Put(central, 0, 4);
        Put(central, offset, 4);
        central += name;
    }
    const auto start = static_cast<std::uint32_t>(output.size());
    output += central;
    Put(output, 0x06054b50, 4); Put(output, 0, 4);
    Put(output, static_cast<std::uint32_t>(files.size()), 2);
    Put(output, static_cast<std::uint32_t>(files.size()), 2);
    Put(output, static_cast<std::uint32_t>(central.size()), 4);
    Put(output, start, 4);
    Put(output, 0, 2);
    return output;
}

void Write(const fs::path& path, std::string_view bytes) {
    std::ofstream file(path, std::ios::binary);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    Check(static_cast<bool>(file), "unable to write fixture");
}

Json Document(std::string id, std::string version = "1.0.0") {
    return Json{{"schema", 1}, {"id", std::move(id)}, {"version", std::move(version)},
        {"name", "Test MOD"}, {"author", "Tests"}, {"kind", "content"},
        {"supports", Json::array({"pal4_rw_11"})}, {"files", Json::array()}};
}

std::string Package(const Json& document) {
    return Zip({{"mod.json", document.dump()}});
}

struct Fixture {
    fs::path root;
    Fixture() {
        GUID guid{};
        Check(SUCCEEDED(CoCreateGuid(&guid)), "unable to allocate fixture ID");
        std::array<wchar_t, 40> name{};
        StringFromGUID2(guid, name.data(), static_cast<int>(name.size()));
        root = fs::temp_directory_path() / (std::wstring(L"PAL4-mod-store-") + name.data());
        Check(fs::create_directory(root), "unable to create fixture");
    }

    ~Fixture() {
        std::error_code error;
        if (root.filename().wstring().starts_with(L"PAL4-mod-store-") &&
            root.parent_path() == fs::temp_directory_path()) fs::remove_all(root, error);
    }
};

class Offline final : public updater::Transport {
public:
    const std::thread::id owner = std::this_thread::get_id();
    std::atomic<unsigned> requests{0};
    std::atomic<bool> cross_thread{false};
    std::map<std::string, std::string> documents;
    std::map<std::string, fs::path> downloads;
    bool slow_download = false;
    bool interrupt_download = false;
    void Cancel() override {}
    void Reset() override {}
    bool Cancelled() const override { return false; }
    std::string Get(const std::string& url) override {
        ++requests;
        if (owner != std::this_thread::get_id()) cross_thread = true;
        return documents.at(url);
    }
    void Download(const std::string& url, const fs::path& path, std::uint64_t size,
        const std::function<void(std::uint64_t)>& progress) override {
        Check(fs::file_size(downloads.at(url)) == size, "wrong requested size");
        if (slow_download) {
            std::ifstream input(downloads.at(url), std::ios::binary);
            std::ofstream output(path, std::ios::binary);
            std::vector<char> block(1024 * 1024);
            std::uint64_t written = 0;
            while (input.read(block.data(), block.size()) || input.gcount() > 0) {
                const auto count = input.gcount();
                output.write(block.data(), count);
                Check(static_cast<bool>(output), "fixture download write failed");
                written += static_cast<std::uint64_t>(count);
                progress(written);
                if (interrupt_download) throw std::runtime_error("fixture connection interrupted");
                Sleep(2);
            }
            Check(written == size, "fixture download truncated");
            return;
        }
        fs::copy_file(downloads.at(url), path);
        progress(size);
    }
};

void TestLargeDownloadProgress() {
    Fixture fixture;
    auto offline = std::make_shared<Offline>();
    offline->slow_download = true;
    mods::Store store(fixture.root, offline);
    const std::string source = "https://example.invalid/large.json";
    const std::string url = "https://example.invalid/large.zip";
    const auto audio = fixture.root / L"voice.mp3";
    const std::string data(50 * 1024 * 1024, 'a');
    Write(audio, data);
    using Phase = mods::Store::TransferPhase;
    for (const auto* version : {"1.0.0", "1.0.1"}) {
        auto manifest = Document("test.large", version);
        manifest["files"].push_back({{"path", "gamedata/PALSound/voice.mp3"},
            {"size", data.size()}, {"sha256", updater::Sha256(audio)}});
        const auto zip = fixture.root / L"large.zip";
        Write(zip, Zip({{"mod.json", manifest.dump()}, {"gamedata/PALSound/voice.mp3", data}}));
        const auto archive_size = fs::file_size(zip);
        offline->downloads[url] = zip;
        offline->documents[source] = Json{{"schema", 1}, {"id", "test.large"},
            {"version", version}, {"size", archive_size}, {"url", url}, {"sha256", updater::Sha256(zip)}}.dump();
        std::vector<Phase> phases;
        std::vector<std::uint64_t> counts;
        const auto progress = [&](Phase phase, std::uint64_t downloaded, std::uint64_t total) {
            Check(total == archive_size && downloaded <= total, "incorrect progress byte count");
            if (phases.empty() || phases.back() != phase) phases.push_back(phase);
            if (phase == Phase::downloading) counts.push_back(downloaded);
        };
        if (store.List().empty()) {
            store.InstallFromCatalog(store.InspectSource(source), false, progress);
        } else {
            const auto update = store.CheckUpdate("test.large").value();
            offline->interrupt_download = true;
            Rejects([&] { store.InstallUpdate(update, progress); }, "interrupted update did not fail");
            Check(phases == std::vector{Phase::downloading} && counts.size() == 2 &&
                counts.front() == 0 && counts.back() > 0 && counts.back() < archive_size,
                "interrupted download advanced past its actual progress");
            Check(store.List().front().manifest.version == "1.0.0", "interruption replaced the current MOD");
            phases.clear();
            counts.clear();
            offline->interrupt_download = false;
            store.InstallUpdate(update, progress);
        }
        Check(phases == std::vector{Phase::downloading, Phase::verifying, Phase::extracting, Phase::installing},
            "download did not report each phase in order");
        Check(counts.size() > 2 && counts.front() == 0 && counts.back() == archive_size &&
            std::is_sorted(counts.begin(), counts.end()), "download did not report intermediate byte counts");
        Check(store.List().front().manifest.version == version, "large package was not installed");
    }
}

void TestInstall() {
    Fixture fixture;
    auto transport = std::make_shared<Offline>();
    mods::Store store(fixture.root, transport);
    const std::string source = "https://example.invalid/update.json";
    const std::string url = "https://example.invalid/mod.zip";
    const std::string catalog = "https://example.invalid/catalog.json";
    transport->documents[catalog] = Json{{"schema", 1}, {"entries", Json::array({
        {{"id", "pal4plus.gamepatch"}, {"update_url", source}},
        {{"id", "pal4plus.widescreen"}, {"update_url", source}, {"size", 1234u}},
        {{"id", "test.alpha"}, {"update_url", source}, {"version", "1.0.0"}},
    })}}.dump();
    const auto entries = store.ReadCatalog(catalog);
    Check(entries.size() == 2 && entries[0].id == "pal4plus.widescreen" && entries[1].id == "test.alpha",
        "unsupported official MOD shown in catalog");
    Check(entries[0].download_size == 1234 && !entries[1].download_size, "catalog size must be optional");
    auto alpha = Document("test.alpha");
    alpha["update_url"] = source;
    alpha["panel"] = Json::array({{{"fields", Json::array({
        {{"id", "volume"}, {"label", "Volume"}, {"type", "int"}, {"default", 100}, {"min", 0}, {"max", 300}}
    })}}});
    const auto initial = fixture.root / L"alpha.zip";
    Write(initial, Package(alpha));
    Check(store.InspectPackage(initial).version == "1.0.0", "inspect version");
    store.InstallPackage(initial);
    Check(store.List().size() == 1 && !store.List()[0].enabled, "initial user choice");
    store.SetEnabled("test.alpha", true);
    Check(store.Active("pal4_rw_11").size() == 1 && store.Active("other").empty(), "build selection");
    store.WriteSettings("test.alpha", Json{{"volume", 80}});

    auto beta = Document("test.beta");
    beta["conflicts"] = Json::array({"test.alpha"});
    const auto other = fixture.root / L"beta.zip";
    Write(other, Package(beta));
    store.InstallPackage(other);
    Rejects([&] { store.SetEnabled("test.beta", true); }, "conflict accepted");
    store.Move("test.beta", -1);
    Check(store.List()[0].manifest.id == "test.beta", "priority didn't persist");

    const auto third = fixture.root / L"gamma.zip";
    Write(third, Package(Document("test.gamma")));
    store.InstallPackage(third);
    store.SetEnabled("test.gamma", true);
    store.Move("test.gamma", -2);
    const auto active = store.Active("pal4_rw_11");
    Check(active.size() == 2 && active[0].manifest.id == "test.gamma" &&
        active[1].manifest.id == "test.alpha", "active MOD order must reflect the player's list");
    store.SetEnabled("test.gamma", false);
    Check(store.Active("pal4_rw_11").size() == 1, "disabled MOD is active");

    auto next = alpha;
    next["version"] = "1.1.0";
    const auto update_path = fixture.root / L"next.zip";
    Write(update_path, Package(next));
    transport->documents[source] = Json{{"schema", 1}, {"id", "test.alpha"}, {"version", "1.1.0"}, {"url", url},
        {"size", fs::file_size(update_path)}, {"sha256", updater::Sha256(update_path)}}.dump();
    transport->downloads[url] = update_path;
    const auto release = store.ReadCatalogUpdate(entries[1]);
    Check(release.version == "1.1.0" && release.size == fs::file_size(update_path) &&
        store.InspectSource(source).download_size == fs::file_size(update_path),
        "the displayed version and download size must come from the same release manifest");
    const auto available = store.CheckUpdate("test.alpha");
    Check(available && available->version == "1.1.0", "update unavailable");
    store.InstallUpdate(*available);
    Check(store.Active("pal4_rw_11")[0].manifest.version == "1.1.0", "update did not commit");
    Check(store.ReadSettings("test.alpha").at("volume") == 80, "update overwrote settings");
    store.Rollback("test.alpha");
    Check(store.Active("pal4_rw_11")[0].manifest.version == "1.0.0", "rollback did not commit");

    const auto malicious = fixture.root / L"unsafe.zip";
    Write(malicious, Zip({{"mod.json", alpha.dump()}, {"gamedata/../../escape", "oops"}}));
    Rejects([&] { store.InspectPackage(malicious); }, "ZIP traversal accepted");
    Check(!fs::exists(fixture.root / L"escape"), "ZIP escaped stage");
}

void TestBatchUpdate() {
    namespace launcher = pal4::inject::launcher;
    using Phase = mods::Store::TransferPhase;
    Fixture fixture;
    const auto transport = std::make_shared<Offline>();
    mods::Store store(fixture.root, transport);
    const auto seed = [&](const std::string& id, bool broken) {
        const auto source = "https://example.invalid/" + id + ".json";
        const auto download = "https://example.invalid/" + id + ".zip";
        auto doc = Document(id);
        doc["update_url"] = source;
        doc["panel"] = Json::array({{{"fields", Json::array({
            {{"id", "volume"}, {"label", "Volume"}, {"type", "int"}, {"default", 100}, {"min", 0}, {"max", 100}}
        })}}});
        const auto original = fixture.root / (id + "-old.zip");
        Write(original, Package(doc));
        store.InstallPackage(original);

        doc["version"] = "1.1.0";
        const auto next = fixture.root / (id + "-new.zip");
        Write(next, Package(doc));
        transport->downloads[download] = next;
        transport->documents[source] = Json{{"schema", 1}, {"id", id}, {"version", "1.1.0"},
            {"url", download}, {"size", fs::file_size(next)},
            {"sha256", broken ? std::string(64, '0') : updater::Sha256(next)}}.dump();
    };
    seed("test.batch.disabled", false);
    seed("test.batch.broken", true);
    seed("test.batch.enabled", false);
    store.SetEnabled("test.batch.enabled", true);
    store.Move("test.batch.enabled", -2);
    const Json settings = {{"volume", 42}};
    store.WriteSettings("test.batch.enabled", settings);
    store.WriteSettings("test.batch.disabled", settings);
    const std::vector<std::string> order = {"test.batch.enabled", "test.batch.disabled", "test.batch.broken"};

    const auto installed = store.List();
    std::unordered_map<std::string, mods::Update> selected;
    for (const auto& row : installed)
        selected.emplace(row.manifest.id, store.CheckUpdate(row.manifest.id).value());
    const auto pending = launcher::PendingModUpdates(installed, selected);

    // Put the corrupt package between the two good ones, independently of load order.
    std::vector<launcher::UpdateBatchItem> batch;
    for (const auto* id : {"test.batch.enabled", "test.batch.broken", "test.batch.disabled"}) {
        const auto item = std::find_if(pending.begin(), pending.end(), [&](const auto& candidate) {
            return candidate.entry.id == id;
        });
        Check(item != pending.end(), "checked MOD missing from batch");
        batch.push_back(*item);
    }

    launcher::TransferControl control(std::make_unique<Offline>());
    const auto result = launcher::RunModBatch(batch, store, control, [](auto&&...) {});
    Check(result.completed == std::vector<std::string>{order[0], order[1]} &&
          result.failures.size() == 1 && !result.cancelled && result.skipped == 0,
          "corrupt package blocked a later update or reported success");

    const auto after = store.List();
    Check(after.size() == 3, "batch altered the installed MOD count");
    for (std::size_t i = 0; i < after.size(); ++i)
        Check(after[i].manifest.id == order[i] && after[i].enabled == (i == 0),
              "batch changed the player's priority or enabled state");
    Check(after[0].manifest.version == "1.1.0" && after[1].manifest.version == "1.1.0" &&
          after[2].manifest.version == "1.0.0" && after[0].settings == settings && after[1].settings == settings,
          "batch lost versions or user settings");
    store.Rollback(order[0]);
    store.Rollback(order[1]);
    Check(store.List()[0].manifest.version == "1.0.0" && store.List()[1].manifest.version == "1.0.0",
          "successful batch updates did not retain rollback versions");

    const std::vector<launcher::UpdateBatchItem> good{batch.front(), batch.back()};
    const auto stopped = launcher::RunModBatch(good, store, control,
        [&](const auto&, std::size_t item, std::size_t, Phase phase, auto, auto) {
            if (phase != Phase::verifying) return;
            if (item == 1) control.Skip();
            else control.Cancel();
        });
    Check(stopped.completed.empty() && stopped.failures.empty() && stopped.skipped == 1 &&
          stopped.cancelled && stopped.remaining == 1, "skip/cancel did not stop the selected items cleanly");
    Check(store.List()[0].manifest.version == "1.0.0" && store.List()[1].manifest.version == "1.0.0",
          "skipped or cancelled update reached the install transaction");
}

void TestDependencies() {
    Fixture fixture;
    mods::Store store(fixture.root);
    const auto install = [&](const Json& doc) {
        const auto zip = fixture.root / L"dependency.zip";
        Write(zip, Package(doc));
        store.InstallPackage(zip);
    };
    auto base = Document("test.base");
    auto mid = Document("test.mid");
    mid["dependencies"] = Json::array({{{"id", "test.base"}, {"min_version", "1.0.0"}, {"load_order", "after"}}});
    auto leaf = Document("test.leaf");
    leaf["dependencies"] = Json::array({{{"id", "test.mid"}, {"min_version", "1.0.0"}, {"load_order", "before"}}});
    install(leaf); install(mid); install(base);
    Rejects([&] { store.SetEnabled("test.leaf", true); }, "missing enabled transitive dependencies accepted");
    Rejects([&] { store.SetEnabled("test.mid", true); }, "disabled dependency accepted");
    store.SetEnabled("test.base", true);
    store.SetEnabled("test.mid", true);
    store.SetEnabled("test.leaf", true);
    const auto active = store.Active("pal4_rw_11");
    Check(active.size() == 3 && active[2].manifest.id == "test.mid",
        "explicit priority and transitive activation order incorrect");
    Rejects([&] { store.SetEnabled("test.base", false); }, "disabled a dependency in use");
    Rejects([&] { store.Uninstall("test.mid"); }, "uninstalled a dependency in use");
    Rejects([&] { store.Move("test.mid", -2); }, "moved a MOD across explicit priority constraint");

    auto broken_update = base;
    broken_update["version"] = "1.1.0";
    broken_update["dependencies"] = Json::array({{{"id", "test.missing"}, {"min_version", "1.0.0"}}});
    Rejects([&] { install(broken_update); }, "update introduced an unsatisfied dependency");
    Check(store.Active("pal4_rw_11").size() == 3, "failed update changed active state");
    base["version"] = "1.1.0";
    install(base);
    mid["version"] = "1.1.0";
    mid["dependencies"][0]["min_version"] = "1.1.0";
    install(mid);
    Rejects([&] { store.Rollback("test.base"); }, "rollback violated minimum version");

    auto cycle_a = Document("test.cycle_a");
    cycle_a["dependencies"] = Json::array({{{"id", "test.cycle_b"}, {"min_version", "1.0.0"}}});
    auto cycle_b = Document("test.cycle_b");
    cycle_b["dependencies"] = Json::array({{{"id", "test.cycle_a"}, {"min_version", "1.0.0"}}});
    install(cycle_a); install(cycle_b);
    Rejects([&] { store.SetEnabled("test.cycle_a", true); }, "disabled cycle activated");
    Check(store.Active("pal4_rw_11").size() == 3, "disabled cycle disturbed unrelated active MODs");
    const auto state_path = fixture.root / L"mods/packages/state.json";
    std::ifstream state_file(state_path, std::ios::binary);
    Json state;
    state_file >> state;
    state_file.close();
    state["entries"]["test.cycle_a"]["enabled"] = true;
    state["entries"]["test.cycle_b"]["enabled"] = true;
    Write(state_path, state.dump());
    Check(store.Active("pal4_rw_11").size() == 3, "legacy cyclic state activated dependency cycle");
    store.DisableAll();
    const auto disabled = store.List();
    Check(std::none_of(disabled.begin(), disabled.end(),
        [](const mods::Installed& mod) { return mod.enabled; }), "DisableAll left a MOD enabled");
    Check(store.Active("pal4_rw_11").empty(), "DisableAll kept MODs active");
    auto duplicate = cycle_a;
    duplicate["dependencies"].push_back(duplicate["dependencies"][0]);
    Rejects([&] { mods::ParseManifest(duplicate.dump()); }, "duplicate dependency accepted");
    auto self = cycle_a;
    self["dependencies"][0]["id"] = "test.cycle_a";
    Rejects([&] { mods::ParseManifest(self.dump()); }, "self dependency accepted");
    auto bad_order = cycle_a;
    bad_order["dependencies"][0]["load_order"] = "middle";
    Rejects([&] { mods::ParseManifest(bad_order.dump()); }, "invalid load order accepted");
}

void TestProxyNeverProvisionsExecutable() {
    Fixture fixture;
    const auto payload = fixture.root / "payload";
    const auto game = fixture.root / "game";
    const auto executable = game / "PAL4.exe";
    const auto alternate = game / "launch.exe";
    fs::create_directory(payload);
    fs::create_directory(game);
    Write(payload / "PAL4.exe", "unverified bundle executable");
    Write(alternate, "existing launcher");
    const auto alternate_hash = updater::Sha256(alternate);

    std::string error;
    Check(!mods::InstallProxy(executable, payload, error) && !fs::exists(executable),
          "installed an executable into a directory without game resources");
    fs::create_directory(game / "gamedata");
    Write(game / "gamedata/ui.cpk", "fixture UI");
    Write(game / "gamedata/script.cpk", "fixture scripts");
    Check(!mods::InstallProxy(executable, payload, error) && !fs::exists(executable),
          "unverified bundled executable reached the target path");
    Write(executable, "existing incompatible game");
    const auto existing_hash = updater::Sha256(executable);
    Check(!mods::InstallProxy(executable, payload, error) && updater::Sha256(executable) == existing_hash,
          "overwrote an existing incompatible PAL4.exe");
    Check(!mods::InstallProxy(alternate, payload, error) && updater::Sha256(alternate) == alternate_hash,
          "modified an existing launch.exe");
    fs::remove(alternate);
    Check(!mods::InstallProxy(alternate, payload, error) && !fs::exists(alternate),
          "created launch.exe instead of PAL4.exe");
}

void TestHostProvisioningOnEnable() {
    Fixture fixture;
    int provision_calls = 0;
    bool provision_fails = true;
    mods::Store store(fixture.root, {}, [&] {
        ++provision_calls;
        if (provision_fails) throw std::runtime_error("injected host provisioning failure");
    });
    const auto package = fixture.root / L"content.zip";
    Write(package, Package(Document("test.provision")));
    store.InstallPackage(package);
    Check(provision_calls == 0 && !store.List().at(0).enabled, "disabled package install provisioned the host");

    Rejects([&] { store.SetEnabled("test.missing", true); }, "missing MOD accepted for enabling");
    Check(provision_calls == 0, "invalid enable provisioned the host");
    Rejects([&] { store.SetEnabled("test.provision", true); }, "failed provisioning accepted while enabling");
    Check(provision_calls == 1 && !store.List().at(0).enabled, "failed provisioning changed the enable flag");

    provision_fails = false;
    store.SetEnabled("test.provision", true);
    Check(provision_calls == 2 && store.List().at(0).enabled, "successful provisioning did not enable MOD");
    provision_fails = true;
    store.SetEnabled("test.provision", false);
    Check(provision_calls == 2 && !store.List().at(0).enabled, "disabling a MOD provisioned the host");
}

void TestUninstall() {
    Fixture fixture;
    mods::Store store(fixture.root);
    auto document = Document("test.remove");
    document["panel"] = Json::array({{{"fields", Json::array({
        {{"id", "volume"}, {"label", "Volume"}, {"type", "int"}, {"default", 100}, {"min", 0}, {"max", 300}}
    })}}});
    const auto first = fixture.root / L"first.zip";
    const auto second = fixture.root / L"second.zip";
    const auto other = fixture.root / L"other.zip";
    Write(first, Package(document));
    document["version"] = "1.1.0";
    Write(second, Package(document));
    Write(other, Package(Document("test.keep")));
    store.InstallPackage(first);
    store.InstallPackage(second);
    store.InstallPackage(other);
    store.SetEnabled("test.remove", true);
    store.WriteSettings("test.remove", Json{{"volume", 80}});

    const auto installed = store.List();
    Check(installed.size() == 2 && installed[0].previous_version == "1.0.0", "uninstall fixture has no previous version");
    const auto versions = installed[0].directory.parent_path();
    const auto settings = versions.parent_path() / L"settings.json";
    const auto state_path = versions.parent_path().parent_path() / L"state.json";
    const auto locked_state = CreateFileW(state_path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Check(locked_state != INVALID_HANDLE_VALUE, "unable to block the uninstall state commit");
    bool refused = false;
    try { store.Uninstall("test.remove", true); } catch (const std::exception&) { refused = true; }
    CloseHandle(locked_state);
    Check(refused && fs::exists(versions / L"1.0.0") && fs::exists(versions / L"1.1.0") &&
          store.ReadSettings("test.remove").at("volume") == 80 && store.List()[0].enabled,
          "failed uninstall did not restore versions, settings and state");

    document["name"] = "Changed same-version package";
    Write(second, Package(document));
    Rejects([&] { store.InstallPackage(second); }, "same-version package changed before uninstall");
    store.Uninstall("test.remove");
    const auto remaining = store.List();
    Check(remaining.size() == 1 && remaining[0].manifest.id == "test.keep" &&
          !fs::exists(versions) && fs::is_regular_file(settings), "uninstall removed incorrect files or order state");
    Rejects([&] { store.Rollback("test.remove"); }, "uninstalled version was still available for rollback");

    store.InstallPackage(second);
    const auto reinstalled = store.List();
    Check(reinstalled.size() == 2 && reinstalled[1].manifest.name == "Changed same-version package" &&
          reinstalled[1].previous_version.empty() && !reinstalled[1].enabled &&
          reinstalled[1].settings.at("volume") == 80, "fresh reinstall did not preserve only the settings");
    store.Uninstall("test.remove", true);
    Check(!fs::exists(versions) && !fs::exists(settings), "purge left uninstall files behind");
    store.InstallPackage(second);
    Check(store.ReadSettings("test.remove").empty(), "purged settings reappeared after reinstall");
}

class AuthorKey {
public:
    AuthorKey() {
        Check(BCryptOpenAlgorithmProvider(&ecdsa_, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) >= 0 &&
            BCryptOpenAlgorithmProvider(&sha_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 &&
            BCryptGenerateKeyPair(ecdsa_, &key_, 256, 0) >= 0 && BCryptFinalizeKeyPair(key_, 0) >= 0,
            "failed to create signing key");
    }

    ~AuthorKey() {
        if (key_) BCryptDestroyKey(key_);
        if (sha_) BCryptCloseAlgorithmProvider(sha_, 0);
        if (ecdsa_) BCryptCloseAlgorithmProvider(ecdsa_, 0);
    }

    std::string Public() const {
        std::array<UCHAR, sizeof(BCRYPT_ECCKEY_BLOB) + 64> raw{};
        ULONG size = 0;
        Check(BCryptExportKey(key_, nullptr, BCRYPT_ECCPUBLIC_BLOB, raw.data(),
            static_cast<ULONG>(raw.size()), &size, 0) >= 0 && size == raw.size(), "key export failed");
        constexpr char hex[] = "0123456789abcdef";
        std::string result;
        for (std::size_t pos = sizeof(BCRYPT_ECCKEY_BLOB); pos < raw.size(); ++pos) {
            result += hex[raw[pos] >> 4];
            result += hex[raw[pos] & 15];
        }
        return result;
    }

    std::string Sign(std::string bytes) const {
        std::array<UCHAR, 32> digest{};
        std::string signature(64, '\0');
        ULONG size = 0;
        BCRYPT_HASH_HANDLE value = nullptr;
        Check(bytes.size() <= (std::numeric_limits<ULONG>::max)() &&
            BCryptCreateHash(sha_, &value, nullptr, 0, nullptr, 0, 0) >= 0, "hash initialization failed");
        struct HashGuard { BCRYPT_HASH_HANDLE value; ~HashGuard() { BCryptDestroyHash(value); } } hash{value};
        Check((bytes.empty() || BCryptHashData(value, reinterpret_cast<PUCHAR>(bytes.data()),
                static_cast<ULONG>(bytes.size()), 0) >= 0) &&
            BCryptFinishHash(value, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0 &&
            BCryptSignHash(key_, nullptr, digest.data(), static_cast<ULONG>(digest.size()),
                reinterpret_cast<PUCHAR>(signature.data()), static_cast<ULONG>(signature.size()), &size, 0) >= 0 &&
            size == signature.size(), "sign failed");
        return signature;
    }

private:
    BCRYPT_ALG_HANDLE ecdsa_ = nullptr;
    BCRYPT_ALG_HANDLE sha_ = nullptr;
    BCRYPT_KEY_HANDLE key_ = nullptr;
};

void TestSupportEntries() {
    Fixture fixture;
    mods::Store store(fixture.root);
    auto document = Document("test.support");
    const std::string path = "assets/sponsor.png";
    const std::string image = "support image fixture";
    auto image_file = fixture.root / L"image.png";
    Write(image_file, image);
    document["feedback"] = {{"url", "https://example.org/issues"}, {"description", "Feedback instructions"}};
    document["sponsor"] = {{"image", path}};
    document["files"].push_back({{"path", path}, {"size", image.size()}, {"sha256", updater::Sha256(image_file)}});
    const auto package = fixture.root / L"support.zip";
    Write(package, Zip({{"mod.json", document.dump()}, {path, image}}));
    store.InstallPackage(package);
    const auto installed = store.List();
    Check(installed.size() == 1 && installed[0].error.empty() &&
        installed[0].manifest.feedback && installed[0].manifest.feedback->url == "https://example.org/issues" &&
        installed[0].manifest.sponsor && installed[0].manifest.sponsor->image == path,
        "feedback and sponsor declarations did not survive installation");
    Check(store.ReadSupportImage("test.support", "1.0.0", path) == image, "support image read failed");
    Rejects([&] { store.ReadSupportImage("test.support", "1.0.1", path); }, "support image read for stale version");
    Rejects([&] { store.ReadSupportImage("test.support", "1.0.0", "mod.json"); }, "read an undeclared image");
    auto replaced = image;
    replaced[0] = 'X';
    Write(installed[0].directory / path, replaced);
    Rejects([&] { store.ReadSupportImage("test.support", "1.0.0", path); },
        "support image accepted a same-size modified file");

    auto invalid = document;
    invalid["feedback"]["url"] = "file:///example.html";
    Rejects([&] { mods::ParseManifest(invalid.dump()); }, "feedback accepted a non-HTTPS URL");
    invalid = document;
    invalid["sponsor"]["image"] = "assets/../escape.png";
    Rejects([&] { mods::ParseManifest(invalid.dump()); }, "support image accepted path traversal");
    invalid = document;
    invalid["sponsor"]["image"] = "assets/missing.png";
    Rejects([&] { mods::ParseManifest(invalid.dump()); }, "accepted an absent support image");
    invalid = document;
    invalid["files"][0]["size"] = 3ULL * 1024 * 1024;
    Rejects([&] { mods::ParseManifest(invalid.dump()); }, "accepted an oversized support image");
    invalid = document;
    invalid.erase("sponsor");
    Rejects([&] { mods::ParseManifest(invalid.dump()); }, "accepted an unreferenced assets/ file");
    const auto legacy = mods::ParseManifest(Document("test.legacy").dump());
    Check(!legacy.feedback && !legacy.sponsor, "legacy manifest has a synthetic support action");
}

void TestDeclaredConflicts() {
    auto first = Document("test.first");
    first["kind"] = "native";
    first["claims"] = nlohmann::json::array({"test.exclusive"});
    first["entry"] = "bin/test.dll";
    first["public_key"] = std::string(128, 'a');
    first["files"] = nlohmann::json::array({
        {{"path", "bin/test.dll"}, {"size", 1u}, {"sha256", std::string(64, 'a')}}
    });
    auto second = first;
    second["id"] = "test.second";
    const auto first_manifest = mods::ParseManifest(first.dump());
    Check(mods::HasConflict(first_manifest, mods::ParseManifest(second.dump())),
          "overlapping exclusive claims accepted");
    second["claims"] = nlohmann::json::array({"test.other"});
    Check(!mods::HasConflict(first_manifest, mods::ParseManifest(second.dump())),
          "distinct exclusive claims rejected");
    second["kind"] = "content";
    Rejects([&] { mods::ParseManifest(second.dump()); }, "content claimed native capability");

    first.erase("claims");
    first["patch_ranges"] = Json::array({{{"build", "pal4_rw_11"}, {"rva", 0x1000}, {"size", 0x10}}});
    auto nearby = first;
    nearby["id"] = "test.nearby";
    nearby["patch_ranges"][0]["rva"] = 0x1010;
    const auto ranged = mods::ParseManifest(first.dump());
    Check(!mods::HasConflict(ranged, mods::ParseManifest(nearby.dump())),
        "adjacent half-open code ranges were treated as overlapping");
    nearby["patch_ranges"][0]["rva"] = 0x100f;
    Check(mods::HasConflict(ranged, mods::ParseManifest(nearby.dump())), "overlapping code ranges accepted");
    Check(!mods::HasConflict(ranged, ranged), "same MOD code ranges were treated as a conflict");

    nearby["patch_ranges"][0]["build"] = "pal4_voice";
    Rejects([&] { mods::ParseManifest(nearby.dump()); }, "code range claimed an unsupported build");
    nearby["supports"] = Json::array({"pal4_rw_11", "pal4_voice"});
    Check(!mods::HasConflict(ranged, mods::ParseManifest(nearby.dump())), "code ranges from different builds conflict");
    nearby["patch_ranges"][0]["rva"] = 0xffff'ffff;
    nearby["patch_ranges"][0]["size"] = 1;
    Check(mods::ParseManifest(nearby.dump()).patch_ranges[0].rva == 0xffff'ffff,
        "last byte in x86 address space rejected");
    nearby["patch_ranges"][0]["size"] = 2;
    Rejects([&] { mods::ParseManifest(nearby.dump()); }, "code range extended beyond x86 address space");

    auto content = Document("test.content");
    content["patch_ranges"] = first["patch_ranges"];
    Rejects([&] { mods::ParseManifest(content.dump()); }, "content declared code ranges");
}

void TestRequiredHooks() {
    auto native = Document("test.required_hooks");
    native["kind"] = "native";
    native["entry"] = "bin/example.dll";
    native["public_key"] = std::string(128, '1');
    native["files"] = Json::array({{{"path", "bin/example.dll"}, {"size", 1U},
        {"sha256", std::string(64, '0')}}});
    Check(!mods::ParseManifest(native.dump()).required_hooks, "old hook declaration must remain absent");
    native["required_hooks"] = Json::array();
    const auto empty = mods::ParseManifest(native.dump()).required_hooks;
    Check(empty && empty->empty(), "empty hook list must be distinguishable from a legacy manifest");
    native["required_hooks"] = Json::array({"gi_talk", "audio_system_play_music"});
    const auto parsed = mods::ParseManifest(native.dump()).required_hooks;
    Check(parsed == std::vector{pal4::inject::HookId::gi_talk,
                                pal4::inject::HookId::audio_system_play_music}, "hook list parsed incorrectly");
    native["required_hooks"] = Json::array({"gi_talk", "gi_talk"});
    Rejects([&] { mods::ParseManifest(native.dump()); }, "duplicate host hook accepted");
    native["required_hooks"] = Json::array({"unknown_hook"});
    Rejects([&] { mods::ParseManifest(native.dump()); }, "unknown host hook accepted");
    native["required_hooks"] = Json::array({"rw_camera_begin_update"});
    Rejects([&] { mods::ParseManifest(native.dump()); }, "non-bootstrap hook accepted");
    auto content = Document("test.content_hooks");
    content["required_hooks"] = Json::array({"gi_talk"});
    Rejects([&] { mods::ParseManifest(content.dump()); }, "content package declared engine hooks");
}

void TestSignature() {
    Fixture fixture;
    const auto transport = std::make_shared<Offline>();
    mods::Store store(fixture.root, transport);
    AuthorKey author;
    const auto payload = fixture.root / L"compiled.dll";
    Write(payload, "test package data");
    const std::string source = "https://example.invalid/native.json";
    const std::string download = "https://example.invalid/native-1.1.zip";
    auto doc = Document("test.native");
    doc["update_url"] = source;
    doc["kind"] = "native";
    doc["entry"] = "bin/example.dll";
    doc["public_key"] = author.Public();
    doc["files"] = Json::array({{{"path", "bin/example.dll"}, {"size", fs::file_size(payload)},
        {"sha256", updater::Sha256(payload)}}});
    const auto bytes = doc.dump();
    const auto signature = author.Sign(bytes);
    const auto package = fixture.root / L"native.zip";
    auto fake = signature;
    fake[0] ^= 1;
    Write(package, Zip({{"mod.json", bytes}, {"mod.sig", fake}, {"bin/example.dll", "test package data"}}));
    Rejects([&] { store.InspectPackage(package); }, "tampered signature accepted");
    Write(package, Zip({{"mod.json", bytes}, {"mod.sig", signature}, {"bin/example.dll", "test package data"}}));
    Check(store.InspectPackage(package).public_key == author.Public(), "valid signature rejected");
    Rejects([&] { store.InstallPackage(package); }, "unconfirmed author key accepted");
    Rejects([&] { store.InstallPackage(package, mods::AuthorApproval{"test.other", author.Public()}); },
        "single-package approval accepted another MOD ID");
    store.InstallPackage(package, mods::AuthorApproval{"test.native", author.Public()});
    Check(store.PinnedKey("test.native") == author.Public(), "confirmed author key was not persisted");

    doc["version"] = "1.1.0";
    const auto updated = doc.dump();
    const auto updated_zip = fixture.root / "native-1.1.zip";
    Write(updated_zip, Zip({{"mod.json", updated}, {"mod.sig", author.Sign(updated)},
                           {"bin/example.dll", "test package data"}}));
    const auto feed = Json{{"schema", 1}, {"id", "test.native"}, {"version", "1.1.0"},
        {"public_key", author.Public()}, {"url", download}, {"size", fs::file_size(updated_zip)},
        {"sha256", updater::Sha256(updated_zip)}}.dump();
    transport->documents[source] = feed;
    transport->documents[source + ".sig"] = fake;
    Rejects([&] { store.CheckUpdate("test.native"); }, "tampered update signature accepted");
    transport->documents[source + ".sig"] = author.Sign(feed);
    transport->downloads[download] = updated_zip;

    const auto update = store.CheckUpdate("test.native");
    Check(update.has_value(), "valid signed update not detected");
    store.InstallUpdate(*update);
    Check(store.List()[0].manifest.version == "1.1.0", "signed update not activated");
    store.Rollback("test.native");
    Check(store.List()[0].manifest.version == "1.0.0", "signed update rollback failed");
}

// InstallUpdate must resolve the complete dependency graph atomically using the
// official catalog. Identical author keys are already trusted; a different key
// must never be silently approved just because the root update was approved.
void TestUpdateDependencies() {
    namespace launcher = pal4::inject::launcher;
    Fixture fixture;
    auto transport = std::make_shared<Offline>();
    mods::Store store(fixture.root, transport);
    AuthorKey author, stranger;
    const auto source = [](const std::string& id) { return "https://deps.invalid/" + id + ".json"; };
    const auto download = [](const std::string& id) { return "https://deps.invalid/" + id + ".zip"; };
    const auto signed_package = [&](Json doc, AuthorKey& key, const std::string& suffix) {
        doc["public_key"] = key.Public();
        doc["update_url"] = source(doc.at("id").get<std::string>());
        const auto raw = doc.dump();
        const auto path = fixture.root / (doc.at("id").get<std::string>() + suffix + ".zip");
        Write(path, Zip({{"mod.json", raw}, {"mod.sig", key.Sign(raw)}}));
        return path;
    };
    const auto publish = [&](Json doc, AuthorKey& key) {
        const auto id = doc.at("id").get<std::string>();
        const auto version = doc.at("version").get<std::string>();
        const auto path = signed_package(doc, key, "-" + version);
        const auto feed = Json{{"schema", 1}, {"id", id}, {"version", version},
            {"public_key", key.Public()}, {"url", download(id)},
            {"size", fs::file_size(path)}, {"sha256", updater::Sha256(path)}}.dump();
        transport->documents[source(id)] = feed;
        transport->documents[source(id) + ".sig"] = key.Sign(feed);
        transport->downloads[download(id)] = path;
        return Json{{"id", id}, {"name", id}, {"update_url", source(id)}, {"public_key", key.Public()}};
    };
    const auto install_old = [&](Json doc) {
        const auto id = doc.at("id").get<std::string>();
        store.InstallPackage(signed_package(doc, author, "-old"), mods::AuthorApproval{id, author.Public()});
    };
    const auto row = [&](const std::string& id) {
        const auto entries = store.List();
        const auto it = std::find_if(entries.begin(), entries.end(), [&](const auto& item) {
            return item.manifest.id == id;
        });
        Check(it != entries.end(), "expected dependency not installed");
        return *it;
    };
    const auto has = [&](const std::string& id) {
        const auto entries = store.List();
        return std::any_of(entries.begin(), entries.end(), [&](const auto& item) {
            return item.manifest.id == id;
        });
    };
    const auto dependency = [](const char* id, const char* version) {
        return Json{{"id", id}, {"min_version", version}};
    };

    auto base = Document("test.update.base");
    auto main = Document("test.update.main");
    main["dependencies"] = Json::array({dependency("test.update.base", "1.0.0")});
    install_old(base); install_old(main);
    store.SetEnabled("test.update.base", true);
    store.SetEnabled("test.update.main", true);
    auto base_new = base; base_new["version"] = "2.0.0";
    base_new["dependencies"] = Json::array({dependency("test.update.transitive", "1.0.0")});
    auto extra = Document("test.update.extra");
    auto transitive = Document("test.update.transitive");
    auto main_new = main; main_new["version"] = "2.0.0";
    main_new["dependencies"] = Json::array({dependency("test.update.base", "2.0.0"),
                                              dependency("test.update.extra", "1.0.0")});
    const auto main_entry = publish(main_new, author);
    const auto base_entry = publish(base_new, author);
    const auto extra_entry = publish(extra, author);
    const auto transitive_entry = publish(transitive, author);
    transport->documents[mods::kOfficialCatalogUrl] = Json{{"schema", 1}, {"entries", Json::array({
        main_entry, base_entry, extra_entry, transitive_entry})}}.dump();
    const auto update = store.CheckUpdate("test.update.main");
    Check(update.has_value(), "root update missing");
    int verified = 0;
    Rejects([&] {
        store.InstallUpdate(*update, [&](auto phase, auto, auto) {
            if (phase == mods::Store::TransferPhase::verifying && ++verified == 3)
                throw std::runtime_error("cancelled by player");
        });
    }, "cancelled dependency update accepted");
    Check(verified == 3 && !has("test.update.extra") &&
          row("test.update.main").manifest.version == "1.0.0" && row("test.update.main").enabled &&
          row("test.update.base").manifest.version == "1.0.0" && row("test.update.base").enabled,
          "cancellation left a partial upgrade");
    store.InstallUpdate(*update);
    Check(row("test.update.main").manifest.version == "2.0.0" && row("test.update.main").enabled,
          "root update did not preserve enabled state");
    Check(row("test.update.base").manifest.version == "2.0.0" && row("test.update.base").enabled &&
          row("test.update.extra").enabled && row("test.update.transitive").enabled,
          "update did not install and enable full dependency graph");
    Rejects([&] { store.Rollback("test.update.base"); }, "dependency rollback broke enabled root");
    store.Rollback("test.update.main");
    store.Rollback("test.update.base");
    Check(row("test.update.main").manifest.version == "1.0.0" &&
          row("test.update.base").manifest.version == "1.0.0", "individual rollback versions lost");

    // The dependency may also be queued later in "update all". Do not
    // apply the same version twice or report a spurious failure.
    const auto base_update = store.CheckUpdate("test.update.base");
    Check(base_update.has_value(), "batch dependency update missing");
    const std::vector<launcher::UpdateBatchItem> batch{{*update, "main"}, {*base_update, "base"}};
    launcher::TransferControl control(std::make_unique<Offline>());
    const auto result = launcher::RunModBatch(batch, store, control, [](auto&&...) {});
    Check(result.completed.size() == 2 && result.failures.empty() &&
          row("test.update.main").enabled && row("test.update.base").enabled,
          "dependency already upgraded by a batch item was reapplied");

    // A newly required different author is not covered by the root's approval.
    auto unsafe = main_new; unsafe["version"] = "3.0.0";
    unsafe["dependencies"] = Json::array({dependency("test.update.foreign", "1.0.0")});
    auto foreign = Document("test.update.foreign");
    const auto unsafe_entry = publish(unsafe, author);
    const auto foreign_entry = publish(foreign, stranger);
    transport->documents[mods::kOfficialCatalogUrl] = Json{{"schema", 1}, {"entries", Json::array({
        unsafe_entry, foreign_entry})}}.dump();
    const auto before_main = row("test.update.main");
    const auto before_base = row("test.update.base");
    const auto untrusted = store.CheckUpdate("test.update.main");
    Check(untrusted.has_value(), "untrusted scenario root update missing");
    Rejects([&] { store.InstallUpdate(*untrusted); }, "different author's dependency was silently trusted");
    Check(!has("test.update.foreign") && row("test.update.main").manifest.version == before_main.manifest.version &&
          row("test.update.main").enabled == before_main.enabled &&
          row("test.update.base").manifest.version == before_base.manifest.version &&
          row("test.update.base").enabled == before_base.enabled,
          "failed dependency update changed installed state");

    auto unavailable = main_new; unavailable["version"] = "4.0.0";
    unavailable["dependencies"] = Json::array({dependency("test.update.absent", "1.0.0")});
    const auto unavailable_entry = publish(unavailable, author);
    transport->documents[mods::kOfficialCatalogUrl] = Json{{"schema", 1},
        {"entries", Json::array({unavailable_entry})}}.dump();
    const auto missing = store.CheckUpdate("test.update.main");
    Check(missing.has_value(), "missing-dependency scenario update missing");
    Rejects([&] { store.InstallUpdate(*missing); }, "unavailable dependency update accepted");
    Check(!has("test.update.absent") && row("test.update.main").manifest.version == before_main.manifest.version &&
          row("test.update.main").enabled == before_main.enabled &&
          row("test.update.base").manifest.version == before_base.manifest.version,
          "missing dependency update changed state");

    publish(unsafe, author);
    transport->documents[mods::kOfficialCatalogUrl] = Json{{"schema", 1},
        {"entries", Json::array({unsafe_entry, foreign_entry})}}.dump();
    int approvals = 0;
    store.SetUpdateHooks({[&](const mods::CatalogEntry& entry) {
        ++approvals;
        return entry.id == "test.update.foreign" && entry.public_key == stranger.Public();
    }, {}});
    store.InstallUpdate(store.CheckUpdate("test.update.main").value());
    Check(approvals == 1 && row("test.update.foreign").enabled,
          "explicit author approval did not install the dependency");
    store.SetUpdateHooks({});

    // Installing dependencies for a disabled root must not activate the root.
    auto disabled = Document("test.update.disabled");
    install_old(disabled);
    auto disabled_new = disabled; disabled_new["version"] = "2.0.0";
    disabled_new["dependencies"] = Json::array({dependency("test.update.disableddep", "1.0.0")});
    auto disabled_dep = Document("test.update.disableddep");
    const auto disabled_entry = publish(disabled_new, author);
    const auto disabled_dep_entry = publish(disabled_dep, author);
    transport->documents[mods::kOfficialCatalogUrl] = Json{{"schema", 1}, {"entries", Json::array({
        disabled_entry, disabled_dep_entry})}}.dump();
    const auto disabled_update = store.CheckUpdate("test.update.disabled");
    Check(disabled_update.has_value(), "disabled root update missing");
    store.InstallUpdate(*disabled_update);
    Check(row("test.update.disabled").manifest.version == "2.0.0" && !row("test.update.disabled").enabled,
          "updating disabled root enabled it");
    Check(has("test.update.disableddep") && !row("test.update.disableddep").enabled,
          "disabled root unexpectedly activated newly installed dependency");
}

void TestRetiredDependencies() {
    for (const bool enabled : {true, false}) {
        Fixture fixture;
        mods::Store store(fixture.root);
        AuthorKey author, other;
        const auto package = [&](const Json& doc, AuthorKey& key, const char* suffix) {
            auto signed_doc = doc;
            signed_doc["public_key"] = key.Public();
            const auto raw = signed_doc.dump();
            const auto path = fixture.root / (doc.at("id").get<std::string>() + suffix + ".zip");
            Write(path, Zip({{"mod.json", raw}, {"mod.sig", key.Sign(raw)}}));
            return path;
        };
        const auto install = [&](const Json& doc, AuthorKey& key) {
            const auto id = doc.at("id").get<std::string>();
            store.InstallPackage(package(doc, key, "-initial"), mods::AuthorApproval{id, key.Public()});
        };
        const auto lookup = [&](const std::string& id) {
            auto entries = store.List();
            return std::find_if(entries.begin(), entries.end(), [&](const auto& e) {
                return e.manifest.id == id;
            }) != entries.end();
        };
        const auto row = [&](const std::string& id) {
            const auto entries = store.List();
            const auto it = std::find_if(entries.begin(), entries.end(), [&](const auto& e) {
                return e.manifest.id == id;
            });
            Check(it != entries.end(), "expected retained MOD missing");
            return *it;
        };
        const auto dep = [](const char* id) { return Json{{"id", id}, {"min_version", "1.0.0"}}; };
        const auto obsolete = Document("test.retire.obsolete");
        const auto shared = Document("test.retire.shared");
        const auto foreign = Document("test.retire.foreign");
        install(obsolete, author); install(shared, author); install(foreign, other);
        auto consumer = Document("test.retire.consumer");
        consumer["dependencies"] = Json::array({dep("test.retire.shared")});
        install(consumer, author); // Disabled references are still ownership references.
        const auto shared_active = Document("test.retire.sharedactive");
        install(shared_active, author);
        auto active_consumer = Document("test.retire.activeconsumer");
        active_consumer["dependencies"] = Json::array({dep("test.retire.sharedactive")});
        install(active_consumer, author);
        auto root = Document("test.retire.root");
        root["dependencies"] = Json::array({dep("test.retire.obsolete"), dep("test.retire.shared"),
                                             dep("test.retire.foreign"), dep("test.retire.sharedactive")});
        install(root, author);
        if (enabled) {
            store.SetEnabled("test.retire.obsolete", true);
            store.SetEnabled("test.retire.shared", true);
            store.SetEnabled("test.retire.foreign", true);
            store.SetEnabled("test.retire.sharedactive", true);
            store.SetEnabled("test.retire.activeconsumer", true);
            store.SetEnabled("test.retire.root", true);
        }
        auto next = root;
        next["version"] = "2.0.0";
        next["dependencies"] = Json::array();
        next["replaces"] = Json::array({"test.retire.obsolete", "test.retire.shared", "test.retire.foreign",
                                        "test.retire.sharedactive"});
        const auto new_package = package(next, author, "-next");

        // Merely inspecting or abandoning a proposed update has no effects.
        (void)store.InspectPackage(new_package);
        Check(lookup("test.retire.obsolete") && row("test.retire.root").manifest.version == "1.0.0",
              "inspection retired a dependency");
        auto future = next;
        future["min_host_version"] = "99.1.2";
        const auto future_package = package(future, author, "-future");
        Rejects([&] { store.InstallPackage(future_package); }, "future minimum host version was accepted");
        Check(lookup("test.retire.obsolete") && lookup("test.retire.shared") && lookup("test.retire.foreign") &&
              row("test.retire.root").manifest.version == "1.0.0" && row("test.retire.root").enabled == enabled,
              "failed update retired a dependency or changed root state");

        store.InstallPackage(new_package);
        Check(!lookup("test.retire.obsolete"), "obsolete unshared same-author dependency not retired");
        Check(lookup("test.retire.shared"), "dependency referenced by disabled MOD was retired");
        Check(lookup("test.retire.sharedactive"), "dependency referenced by another MOD was retired");
        Check(lookup("test.retire.foreign"), "different-author dependency was retired");
        Check(row("test.retire.root").manifest.version == "2.0.0" && row("test.retire.root").enabled == enabled,
              "root update changed enabled state");
        store.Rollback("test.retire.root");
        Check(lookup("test.retire.obsolete") && row("test.retire.root").manifest.version == "1.0.0" &&
              row("test.retire.root").enabled == enabled,
              "rollback did not restore retired dependency and root state");
        Check(row("test.retire.obsolete").enabled == enabled && !row("test.retire.consumer").enabled,
              "rollback changed restored dependency or disabled consumer state");
    }
}

void TestFederatedCatalog() {
    Fixture fixture;
    const auto transport = std::make_shared<Offline>();
    mods::Store store(fixture.root, transport);
    AuthorKey author, other_key;
    const auto author_key = author.Public();
    const auto rotated_key = other_key.Public();
    const std::string central_url = "https://directory.invalid/catalog.json";
    const std::string author_url = "https://author.invalid/catalog.json";
    const std::string author_homepage = "https://author.invalid/";
    const std::string offline_url = "https://offline.invalid/catalog.json";
    const std::string invalid_url = "https://invalid.invalid/catalog.json";
    const std::string overlap_url = "https://overlap.invalid/catalog.json";
    const std::string update_url = "https://author.invalid/new-update.json";
    const std::string download_url = "https://author.invalid/new.zip";
    const auto catalog = [](Json entries) {
        return Json{{"schema", 1}, {"entries", std::move(entries)}};
    };
    const auto registration = [](const std::string& id, const std::string& prefix,
                                  const std::string& url, const std::string& key) {
        return Json{{"id", id}, {"name", "Enrolled author"}, {"catalog_url", url},
                    {"prefixes", Json::array({prefix})}, {"public_key", key}};
    };
    const Json legacy = {{"id", "artist.featured"}, {"name", "Central listing"},
                         {"update_url", "https://directory.invalid/featured.json"}};
    const auto extension = [&](const std::string& id) {
        return Json{{"id", id}, {"update_url", update_url}, {"author", "Self declared"}};
    };
    auto healthy = registration("artist", "artist.", author_url, author_key);
    healthy["homepage"] = author_homepage;
    auto central = catalog(Json::array({legacy}));
    central["authors"] = Json::array({
        registration("offline", "offline.", offline_url, rotated_key),
        registration("invalid", "invalid.", invalid_url, rotated_key),
        healthy,
        registration("overlap", "artist.sub.", overlap_url, rotated_key),
    });
    transport->documents[central_url] = central.dump();
    transport->documents[author_url] = catalog(Json::array({extension("artist.featured")})).dump();
    transport->documents[invalid_url] =
        catalog(Json::array({extension("invalid.valid"), extension("artist.escape")})).dump();
    transport->documents[overlap_url] = catalog(Json::array({extension("artist.sub.stolen")})).dump();

    std::vector<std::string> warnings;
    auto entries = store.ReadCatalog(central_url, &warnings);
    Check(entries.size() == 1 && entries[0].name == "Central listing" && !warnings.empty(),
        "central entry lost or a dead, foreign, or overlapping author catalog was accepted");

    auto fresh_entry = extension("artist.new");
    fresh_entry["description"] = "New author-published MOD";
    fresh_entry["homepage"] = "https://author.invalid/project";
    transport->documents[author_url] =
        catalog(Json::array({extension("artist.featured"), fresh_entry})).dump();
    auto wrong_key = extension("invalid.wrongkey");
    wrong_key["public_key"] = author_key;
    transport->documents[invalid_url] =
        catalog(Json::array({extension("invalid.valid"), wrong_key})).dump();
    warnings.clear();
    entries = store.ReadCatalog(central_url, &warnings);
    Check(entries.size() == 2 && !warnings.empty(), "author publication required editing the central catalog");
    const auto fresh = std::find_if(entries.begin(), entries.end(), [](const auto& entry) {
        return entry.id == "artist.new";
    });
    Check(fresh != entries.end() && fresh->public_key == author_key && fresh->author == "Enrolled author" &&
          fresh->author_homepage == author_homepage && fresh->homepage == "https://author.invalid/project" &&
          fresh->description == "New author-published MOD",
          "federated entry lost its central identity or author-supplied description");

    auto manifest = Document("artist.new");
    manifest["public_key"] = author_key;
    const auto package = fixture.root / L"author-new.zip";
    const auto raw_manifest = manifest.dump();
    Write(package, Zip({{"mod.json", raw_manifest}, {"mod.sig", author.Sign(raw_manifest)}}));
    const auto release = Json{{"schema", 1}, {"id", "artist.new"}, {"version", "1.0.0"},
        {"public_key", author_key}, {"url", download_url}, {"size", fs::file_size(package)},
        {"sha256", updater::Sha256(package)}}.dump();
    transport->documents[update_url] = release;
    transport->documents[update_url + ".sig"] = other_key.Sign(release);
    Rejects([&] { store.ReadCatalogUpdate(*fresh); }, "federated MOD accepted a release signed by another author");
    transport->documents[update_url + ".sig"] = author.Sign(release);
    transport->downloads[download_url] = package;
    store.InstallFromCatalog(*fresh, true);
    const auto installed = store.List();
    Check(installed.size() == 1 && installed[0].manifest.id == "artist.new" &&
          installed[0].manifest.public_key == author_key && installed[0].update_source == update_url,
          "federated MOD installation did not bind the enrolled key and release feed");

    transport->documents.erase(author_url);
    warnings.clear();
    mods::Store reopened(fixture.root, transport);
    entries = reopened.ReadCatalog(central_url, &warnings);
    Check(entries.size() == 2 && !warnings.empty(),
        "author outage did not retain the last valid catalog with a warning");
    central["authors"][2]["catalog_url"] = "https://author.invalid/moved.json";
    transport->documents[central_url] = central.dump();
    Check(reopened.ReadCatalog(central_url).size() == 1, "stale author cache survived a catalog URL change");

    central["authors"][2] = healthy;
    transport->documents[central_url] = central.dump();
    transport->documents[author_url] = catalog(Json::array({fresh_entry})).dump();
    Check(reopened.ReadCatalog(central_url).size() == 2, "restored author catalog was not picked up");

    transport->documents.erase(author_url);
    central["authors"][2]["public_key"] = rotated_key;
    transport->documents[central_url] = central.dump();
    Check(reopened.ReadCatalog(central_url).size() == 1, "stale author cache survived key rotation");
}

void TestCatalogMigration() {
    Fixture fixture;
    auto offline = std::make_shared<Offline>();
    mods::Store store(fixture.root, offline);
    const std::string central = "https://directory.invalid/central";
    const std::string first = "https://first.invalid/catalog";
    const std::string second = "https://second.invalid/catalog";
    const std::string key(128, 'a'), other(128, 'b');
    const auto row = [](const std::string& id, const std::string& signer, std::string name = "Flat") {
        return Json{{"id", id}, {"name", name}, {"public_key", signer},
                    {"update_url", "https://example.invalid/" + id}};
    };
    Json registry{{"schema", 1}, {"entries", Json::array({
        row("first.kept", key), row("other.samekey", key), row("first.removed", key),
        row("first.different", other), row("first.unsigned", ""), row("second.kept", other)})},
        {"authors", Json::array({
            {{"id", "first"}, {"name", "First"}, {"catalog_url", first}, {"public_key", key},
             {"prefixes", Json::array({"first."})}},
            {{"id", "second"}, {"name", "Second"}, {"catalog_url", second}, {"public_key", other},
             {"prefixes", Json::array({"second."})}}
        })}};
    auto& migrate = registry["authors"][0]["migrate_legacy"];
    migrate = true;
    offline->documents[central] = registry.dump();
    offline->documents[second] = Json{{"schema", 1}, {"entries", Json::array({
        row("second.kept", other, "Shadow"), row("second.new", other)})}}.dump();
    Rejects([&] { store.ReadCachedCatalog(central); }, "missing registry produced a preview");
    Check(offline->requests == 0, "cache miss accessed the network");
    auto entries = store.ReadCatalog(central);
    Check(entries.size() == 7 && entries.front().name == "Flat" && entries[2].id == "first.removed",
          "offline author without cache removed its flat entries");
    offline->documents[first] = Json{{"schema", 1}, {"entries", Json::array({
        row("first.new", key), row("first.kept", key, "Replaced"),
        row("first.different", key, "Wrong key"), row("first.unsigned", key, "Unsigned")})}}.dump();
    auto check_migrated = [](const auto& result) {
        Check(result.size() == 7 && result[0].id == "first.kept" && result[0].name == "Replaced" &&
              result[1].id == "other.samekey" && result[2].id == "first.different" &&
              result[2].name == "Flat" && result[3].public_key.empty() && result[4].name == "Flat" &&
              result[5].id == "first.new" && result[6].id == "second.new",
              "migration changed unrelated entries, replaced an unowned ID, or lost registry order");
    };
    check_migrated(store.ReadCatalog(central));
    Check(!offline->cross_thread, "injected transport accessed from worker threads");
    const auto before = offline->requests.load();
    offline->documents[first] = Json{{"schema", 1}, {"entries", Json::array()}}.dump();
    check_migrated(store.ReadCachedCatalog(central));
    Rejects([&] { store.ReadCachedCatalog(first); }, "preview reused a different registry URL");
    Check(offline->requests == before, "catalog preview accessed the network");
    entries = store.ReadCatalog(central);
    Check(entries.size() == 5 && entries.front().id == "other.samekey", "empty author list did not withdraw entries");
    offline->documents.erase(first);
    Check(store.ReadCatalog(central).size() == 5, "cached empty author list resurrected flat listings");
    migrate = false;
    offline->documents[central] = registry.dump();
    Check(store.ReadCatalog(central).size() == 7, "explicit false allowed migration");
    migrate = "true";
    offline->documents[central] = registry.dump();
    std::vector<std::string> warnings;
    Check(store.ReadCatalog(central, &warnings).size() == 7 && !warnings.empty(),
          "non-boolean migration flag accepted");
}

void TestBoundedJobs() {
    std::array<std::atomic<unsigned>, 16> visits{};
    std::atomic<unsigned> active{0};
    std::atomic<bool> concurrent{false};
    mods::ForEachIndex(visits.size(), [&](std::size_t i) {
        ++visits.at(i);
        const auto running = ++active;
        Check(running <= 4, "too many parallel requests");
        if (running > 1) concurrent = true;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!concurrent && i == 0 && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
        --active;
    });
    Check(concurrent && active == 0, "bounded jobs did not overlap or did not join");
    for (const auto& visit : visits) Check(visit == 1, "bounded job missed or repeated an index");
    Rejects([] {
        mods::ForEachIndex(5, [](std::size_t i) {
            if (i == 2) throw std::runtime_error("job failure");
        });
    }, "job exception did not reach caller");
}

void TestOfficialBundleApproval() {
    Fixture fixture;
    mods::Store store(fixture.root);
    AuthorKey author, rotated;
    const auto payload = fixture.root / L"adapter.dll";
    const auto suite = fixture.root / L"official.zip";
    Write(payload, "test official adapter");
    auto wide = Document("pal4plus.widescreen");
    wide["kind"] = "official";
    wide["feature"] = "widescreen";
    Rejects([&] { mods::ParseManifest(wide.dump()); }, "manifest-only official package accepted");
    const std::string wide_entry = "bin/widescreen.dll";
    wide["entry"] = wide_entry;
    wide["public_key"] = author.Public();
    wide["files"] = Json::array({{{"path", wide_entry}, {"size", fs::file_size(payload)},
        {"sha256", updater::Sha256(payload)}}});
    const auto wide_bytes = wide.dump();
    const auto wide_adapter = Zip({{"mod.json", wide_bytes}, {"mod.sig", author.Sign(wide_bytes)},
        {wide_entry, "test official adapter"}});
    const std::string entry = "bin/four_party.dll";
    auto four = Document("pal4plus.four_party");
    four["kind"] = "official";
    four["feature"] = "four_party";
    four["entry"] = entry;
    four["files"] = Json::array({{{"path", entry}, {"size", fs::file_size(payload)},
        {"sha256", updater::Sha256(payload)}}});
    Rejects([&] { mods::ParseManifest(four.dump()); }, "official DLL accepted without a key");
    four["public_key"] = author.Public();
    auto invalid = four;
    invalid["entry"] = "bin/widescreen.dll";
    invalid["files"][0]["path"] = invalid["entry"];
    Rejects([&] { mods::ParseManifest(invalid.dump()); }, "official DLL accepted another feature path");

    const auto write_suite = [&](const AuthorKey& key) {
        const auto bytes = four.dump();
        const auto adapter = Zip({{"mod.json", bytes}, {"mod.sig", key.Sign(bytes)},
            {entry, "test official adapter"}});
        Write(suite, Zip({{"a.p4mod.zip", wide_adapter}, {"b.p4mod.zip", adapter}}));
    };
    write_suite(author);
    const auto inspected = store.InspectBundle(suite);
    Check(inspected.size() == 2 && inspected[1].entry == entry && inspected[1].public_key == author.Public(),
        "signed official adapter inspection failed");
    Rejects([&] { store.InstallBundle(suite); }, "official executable installed without author approval");
    Rejects([&] { store.InstallBundle(suite, {{"pal4plus.widescreen", author.Public()}, {"pal4plus.four_party", rotated.Public()}}); },
        "official executable accepted an unapproved key");
    Check(store.List().empty(), "rejected bundle published MOD state");
    Check(!fs::exists(fixture.root / L"mods/packages/pal4plus.widescreen/versions/1.0.0"),
        "package promoted before validating full bundle");
    store.InstallBundle(suite, {{"pal4plus.widescreen", author.Public()}, {"pal4plus.four_party", author.Public()}});
    Check(store.List().size() == 2 && store.PinnedKey("pal4plus.four_party") == author.Public(),
        "approved official key was not pinned");
    store.InstallBundle(suite);

    four["version"] = "1.1.0";
    four["public_key"] = rotated.Public();
    write_suite(rotated);
    Rejects([&] { store.InstallBundle(suite); }, "official executable key rotated without approval");
    const auto rotated_version = fixture.root / L"mods/packages/pal4plus.four_party/versions/1.1.0";
    Check(!fs::exists(rotated_version), "unapproved rotated payload was promoted");

    const auto state_file = fixture.root / L"mods/packages/state.json";
    const HANDLE read_only = CreateFileW(state_file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Check(read_only != INVALID_HANDLE_VALUE, "unable to lock bundle state fixture");
    bool rejected = false;
    try {
        store.InstallBundle(suite, {{"pal4plus.four_party", rotated.Public()}});
    } catch (const std::exception&) {
        rejected = true;
    }
    CloseHandle(read_only);
    Check(rejected && !fs::exists(rotated_version), "failed publication left a promoted bundle payload");
    Check(store.PinnedKey("pal4plus.four_party") == author.Public(), "failed publication rotated the signer");
    store.InstallBundle(suite, {{"pal4plus.four_party", rotated.Public()}});
    Check(store.PinnedKey("pal4plus.four_party") == rotated.Public(), "approved rotation was not pinned");
}

void TestWidescreenProviderSelection() {
    Fixture fixture;
    mods::Store store(fixture.root);
    AuthorKey author;
    const auto payload = fixture.root / L"wide.dll";
    Write(payload, "wide adapter fixture");
    const auto install = [&](std::string id, bool official) {
        auto doc = Document(id);
        doc["kind"] = official ? "official" : "native";
        doc["feature"] = "widescreen";
        doc["default_enabled"] = official;
        const std::string entry = official ? "bin/widescreen.dll" : "bin/custom.dll";
        doc["entry"] = entry;
        doc["public_key"] = author.Public();
        doc["files"] = Json::array({{{"path", entry}, {"size", fs::file_size(payload)},
            {"sha256", updater::Sha256(payload)}}});
        const auto bytes = doc.dump();
        const auto package = fixture.root / (official ? L"official.zip" : L"native.zip");
        Write(package, Zip({{"mod.json", bytes}, {"mod.sig", author.Sign(bytes)},
            {entry, "wide adapter fixture"}}));
        store.InstallPackage(package, mods::AuthorApproval{id, author.Public()});
    };
    install("test.custom_wide", false);
    const auto enabled = [&](std::string_view id) {
        const auto list = store.List();
        const auto found = std::find_if(list.begin(), list.end(), [&](const auto& mod) { return mod.manifest.id == id; });
        Check(found != list.end(), "provider missing");
        return found->enabled;
    };
    store.SetEnabled("test.custom_wide", true);
    install("pal4plus.widescreen", true);
    Check(enabled("test.custom_wide") && !enabled("pal4plus.widescreen"),
        "default official installation must preserve an existing native selection");
    store.SetEnabled("pal4plus.widescreen", true);
    store.SetEnabled("test.custom_wide", true);
    Check(enabled("test.custom_wide") && !enabled("pal4plus.widescreen"), "native selection was not exclusive");
    store.SetEnabled("pal4plus.widescreen", true);
    Check(enabled("pal4plus.widescreen") && !enabled("test.custom_wide"), "official selection was not exclusive");
    store.SetEnabled("pal4plus.widescreen", false);
    Check(!enabled("pal4plus.widescreen") && !enabled("test.custom_wide"), "disable unexpectedly selected another provider");
    auto invalid = Document("test.invalid_feature");
    invalid["kind"] = "native";
    invalid["feature"] = "graphics";
    invalid["entry"] = "bin/custom.dll";
    invalid["public_key"] = author.Public();
    invalid["files"] = Json::array({{{"path", "bin/custom.dll"}, {"size", fs::file_size(payload)},
        {"sha256", updater::Sha256(payload)}}});
    Rejects([&] { mods::ParseManifest(invalid.dump()); }, "native MOD claimed reserved feature");
}

void TestOfficialCsResources() {
    auto doc = Document("pal4plus.cs_scripts");
    doc["kind"] = "official";
    doc["feature"] = "cs_scripts";
    doc["entry"] = "bin/cs_scripts.dll";
    doc["public_key"] = std::string(128, 'a');
    const auto file = [](const char* path) {
        return Json{{"path", path}, {"size", 1u}, {"sha256", std::string(64, 'a')}};
    };
    doc["files"].push_back(file("bin/cs_scripts.dll"));
    Check(mods::ParseManifest(doc.dump()).files.size() == 1, "adapter-only CS package rejected");
    doc["files"].push_back(file("gamedata/editData/script/Music.CS"));
    Check(mods::ParseManifest(doc.dump()).files.size() == 2, "official CS package resource rejected");

    for (const auto* path : {"gamedata/editData/script/.cs", "gamedata/editData/script/music.csb",
                            "gamedata/editData/script/sub/music.cs", "gamedata/scripts/Music.cs"}) {
        auto invalid = doc;
        invalid["files"][1]["path"] = path;
        Rejects([&] { mods::ParseManifest(invalid.dump()); }, "invalid official CS resource accepted");
    }
    doc["id"] = "pal4plus.graphics";
    doc["feature"] = "graphics";
    doc["entry"] = "bin/graphics.dll";
    doc["files"][0]["path"] = "bin/graphics.dll";
    Rejects([&] { mods::ParseManifest(doc.dump()); }, "unrelated official MOD gained CS resource access");
}

void TestBundleDefaults() {
    Fixture fixture;
    int provision_calls = 0;
    bool provision_fails = true;
    mods::Store store(fixture.root, {}, [&] {
        ++provision_calls;
        if (provision_fails) throw std::runtime_error("injected host provisioning failure");
    });
    AuthorKey author;
    const auto payload = fixture.root / L"adapter.dll";
    const std::string adapter = "test official adapter";
    Write(payload, adapter);
    const std::string entry = "bin/dialogue_volume.dll";
    auto sound = Document("pal4plus.dialogue_volume");
    sound["kind"] = "official";
    sound["feature"] = "dialogue_volume";
    sound["default_enabled"] = true;
    sound["entry"] = entry;
    sound["public_key"] = author.Public();
    sound["files"] = Json::array({{{"path", entry}, {"size", fs::file_size(payload)},
        {"sha256", updater::Sha256(payload)}}});
    sound["panel"] = Json::array({{{"fields", Json::array({
        {{"id", "volume"}, {"label", "Volume"}, {"type", "int"}, {"default", 100}, {"min", 0}, {"max", 300}}
    })}}});
    const auto bytes = sound.dump();
    const auto sound_package = Zip({{"mod.json", bytes}, {"mod.sig", author.Sign(bytes)}, {entry, adapter}});
    const auto single = fixture.root / L"sound.zip";
    Write(single, sound_package);
    const auto suite = fixture.root / L"suite.zip";
    Write(suite, Zip({{"sound.p4mod.zip", sound_package}}));
    fs::create_directory(fixture.root / L"pal4_inject");
    Write(fixture.root / L"pal4_inject/inject_settings.ini", "obsolete config");
    const auto sound_version = fixture.root / L"mods/packages/pal4plus.dialogue_volume/versions/1.0.0";
    const auto state_path = fixture.root / L"mods/packages/state.json";
    const mods::AuthorApproval approval{"pal4plus.dialogue_volume", author.Public()};

    Rejects([&] { store.InstallInitialBundle(suite, {}); }, "unapproved initial bundle installed");
    Check(provision_calls == 0, "unapproved official bundle provisioned the host");
    Rejects([&] { store.InstallPackage(single, approval); }, "failed provisioning accepted during single install");
    Check(provision_calls == 1 && !fs::exists(sound_version) && store.List().empty(),
        "failed provisioning promoted the single package");
    Rejects([&] { store.InstallBundle(suite, {approval}); }, "failed provisioning accepted during bundle install");
    Check(provision_calls == 2 && !fs::exists(sound_version) && store.List().empty(),
        "failed provisioning promoted a bundle payload");
    Check(!fs::exists(state_path), "failed installs prevented an initial seed");

    provision_fails = false;
    Check(store.InstallInitialBundle(suite, {approval}), "fresh store did not install the initial bundle");
    const auto active = store.Active("pal4_rw_11");
    Check(provision_calls == 3 && active.size() == 1, "bundle did not provision and apply package enable default");
    Check(mods::ResolvePanelValues(active[0].manifest.panel, active[0].settings).at("volume") == 100,
        "bundle did not apply package panel default");
    store.SetEnabled("pal4plus.dialogue_volume", false);
    store.WriteSettings("pal4plus.dialogue_volume", Json{{"volume", 42}});
    provision_fails = true;
    store.InstallBundle(suite);
    Check(provision_calls == 3 && store.Active("pal4_rw_11").empty(), "repeat bundle provisioned or replaced choice");
    Check(store.ReadSettings("pal4plus.dialogue_volume").at("volume") == 42, "repeat bundle replaced settings");

    const auto absent_bundle = fixture.root / L"absent-bundle.zip";
    Check(!store.InstallInitialBundle(absent_bundle, {approval}) && provision_calls == 3 &&
          store.Active("pal4_rw_11").empty() && store.ReadSettings("pal4plus.dialogue_volume").at("volume") == 42,
          "existing state did not skip unpacking or preserve user settings during initial seeding");
    store.Uninstall("pal4plus.dialogue_volume");
    Check(fs::is_regular_file(state_path) && store.List().empty(), "uninstall did not preserve empty store state");
    Check(!store.InstallInitialBundle(suite, {approval}) && !fs::exists(sound_version) && store.List().empty(),
          "initial seed reinstalled a MOD after uninstall");
}


void TestRegisteredConflicts() {
    Fixture fixture;
    auto transport = std::make_shared<Offline>();
    mods::Store store(fixture.root, transport);
    const std::string reason = "widescreen layout conflicts with the battle remake.";
    Json registry{{"schema", 1}, {"entries", Json::array({
        {{"id", "widescreen-battle-demo"}, {"mods", Json::array({"test.wide", "test.battle"})},
         {"reason", reason}},
        {{"mods", Json::array({"test.a", "test.b"})}, {"reason", ""}},
        {{"id", "too-small"}, {"mods", Json::array({"test.wide"})}, {"reason", "single MOD"}},
        {{"id", "duplicate"}, {"mods", Json::array({"test.wide", "test.wide"})}, {"reason", "duplicate"}},
        {{"id", "bad-entry"}, {"mods", Json::array({"test.wide", "Invalid ID!"})}, {"reason", "bad ID"}},
    })}};
    transport->documents[mods::kOfficialConflictsUrl] = registry.dump();
    std::vector<std::string> warnings;
    const auto groups = store.ReadConflicts(&warnings);
    Check(groups.size() == 2 && groups[0].id == "widescreen-battle-demo" &&
          groups[0].mods.size() == 2 && groups[0].reason == reason &&
          groups[1].id.empty() && groups[1].mods.size() == 2 && warnings.size() >= 3,
          "conflict registry parsing failed");
    Check(mods::ListedConflict("test.wide", "test.battle", groups) &&
          !mods::ListedConflict("test.wide", "test.third", groups) &&
          !mods::ListedConflict("test.wide", "test.wide", groups), "registered conflict lookup failed");
    Check(store.ReadCachedConflicts().size() == 2, "conflict registry cache missing");

    const auto install = [&](const std::string& id, const std::string& name) {
        auto doc = Document(id);
        doc["name"] = name;
        const auto path = fixture.root / (id + ".zip");
        Write(path, Package(doc));
        store.InstallPackage(path);
    };
    install("test.wide", "Wide");
    install("test.battle", "Battle");
    install("test.third", "Third");
    install("test.a", "A");
    install("test.b", "B");

    store.SetEnabled("test.wide", true);
    std::string error;
    try {
        store.SetEnabled("test.battle", true);
    } catch (const std::exception& ex) {
        error = ex.what();
    }
    Check(error.find("Wide") != std::string::npos && error.find(reason) != std::string::npos,
          "registered conflict accepted or reason missing");
    store.SetEnabled("test.third", true);
    Check(store.Active("pal4_rw_11").size() == 2, "unrelated MOD was blocked by a conflict group");

    store.SetEnabled("test.a", true);
    error.clear();
    try {
        store.SetEnabled("test.b", true);
    } catch (const std::exception& ex) {
        error = ex.what();
    }
    Check(error.find("MOD") == 0 && error.find("A") != std::string::npos &&
          error.find(reason) == std::string::npos, "registered conflict without a reason produced wrong message");

    // Simulate an older state that enabled the conflicting pair before the
    // registry existed: the later MOD stays flagged and is not loaded.
    const auto state_path = fixture.root / L"mods/packages/state.json";
    std::string text;
    {
        std::ifstream input(state_path, std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    }
    auto state = Json::parse(text);
    state["entries"]["test.battle"]["enabled"] = true;
    Write(state_path, state.dump());
    const auto listed = store.List();
    const auto find = [&](const auto& list, std::string_view id) {
        return std::find_if(list.begin(), list.end(), [&](const auto& mod) { return mod.manifest.id == id; });
    };
    const auto battle_row = find(listed, "test.battle");
    const auto wide_row = find(listed, "test.wide");
    Check(battle_row != listed.end() && battle_row->enabled &&
          battle_row->conflict_issue.find(reason) != std::string::npos,
          "stale conflicting selection was not flagged with its reason");
    Check(wide_row != listed.end() && wide_row->conflict_issue.empty(),
          "earlier selection was flagged instead of the later conflicting MOD");
    const auto active = store.Active("pal4_rw_11");
    Check(active.size() == 3 && !std::any_of(active.begin(), active.end(), [](const auto& mod) {
        return mod.manifest.id == "test.battle";
    }), "runtime loaded both sides of a conflict group");
    Check(store.List().size() == 5, "conflict filtering dropped installed MODs");

    store.SetEnabled("test.wide", false);
    const auto after_list = store.List();
    const auto after = find(after_list, "test.battle");
    Check(after != after_list.end() && after->enabled && after->conflict_issue.empty(),
          "conflicting MOD stayed flagged after its partner was disabled");
    const auto active_after = store.Active("pal4_rw_11");
    Check(active_after.size() == 3 && std::any_of(active_after.begin(), active_after.end(), [](const auto& mod) {
        return mod.manifest.id == "test.battle";
    }), "conflicting MOD did not load after the other side was disabled");

    // Offline refresh falls back to the cached registry.
    transport->documents.erase(mods::kOfficialConflictsUrl);
    warnings.clear();
    const auto fallback = store.ReadConflicts(&warnings);
    Check(fallback.size() == 2 && !warnings.empty(),
          "offline conflict refresh did not reuse the cache");

    // Refreshing the official catalog also refreshes the conflict registry;
    // custom catalogs leave the cached registry untouched.
    Fixture official_fixture;
    auto official_transport = std::make_shared<Offline>();
    official_transport->documents[mods::kOfficialCatalogUrl] =
        Json{{"schema", 1}, {"entries", Json::array()}}.dump();
    official_transport->documents[mods::kOfficialConflictsUrl] = registry.dump();
    mods::Store official(official_fixture.root, official_transport);
    Check(official.ReadCatalog(mods::kOfficialCatalogUrl).empty(), "empty official catalog rejected");
    Check(official.ReadCachedConflicts().size() == 2, "official catalog refresh skipped conflict registry");

    Fixture custom_fixture;
    auto custom_transport = std::make_shared<Offline>();
    custom_transport->documents["https://custom.invalid/catalog.json"] =
        Json{{"schema", 1}, {"entries", Json::array()}}.dump();
    custom_transport->documents[mods::kOfficialConflictsUrl] = registry.dump();
    mods::Store custom(custom_fixture.root, custom_transport);
    Check(custom.ReadCatalog("https://custom.invalid/catalog.json").empty() &&
          custom.ReadCachedConflicts().empty() && custom_transport->requests == 1,
          "custom catalog unexpectedly refreshed the official conflict registry");
}


void TestEnablePlan() {
    Fixture fixture;
    auto transport = std::make_shared<Offline>();
    mods::Store store(fixture.root, transport);
    transport->documents[mods::kOfficialConflictsUrl] = Json{{"schema", 1}, {"entries", Json::array({
        {{"id", "wide-battle"}, {"mods", Json::array({"test.wide", "test.battle"})}, {"reason", "wide battle"}},
        {{"id", "leaf-battle"}, {"mods", Json::array({"test.leaf", "test.battle"})}, {"reason", "leaf battle"}},
    })}}.dump();
    store.ReadConflicts();

    const auto install = [&](const Json& doc) {
        const auto id = doc.at("id").get<std::string>();
        const auto path = fixture.root / (id + ".zip");
        Write(path, Package(doc));
        store.InstallPackage(path);
    };
    const auto names = [](const std::vector<mods::PlanItem>& items) {
        std::vector<std::string> ids;
        for (const auto& item : items) ids.push_back(item.id);
        return ids;
    };
    const auto contains = [](const auto& values, const std::string& value) {
        return std::find(values.begin(), values.end(), value) != values.end();
    };

    install(Document("test.wide"));
    install(Document("test.battle"));
    auto mid = Document("test.mid");
    mid["dependencies"] = Json::array({{{"id", "test.base"}, {"min_version", "1.0.0"}}});
    auto leaf = Document("test.leaf");
    leaf["dependencies"] = Json::array({{{"id", "test.mid"}, {"min_version", "1.0.0"}}});
    auto needs = Document("test.needs");
    needs["dependencies"] = Json::array({{{"id", "test.absent"}, {"min_version", "1.0.0"}}});
    auto old = Document("test.old");
    old["dependencies"] = Json::array({{{"id", "test.base"}, {"min_version", "2.0.0"}}});
    auto on_base = Document("test.onbase");
    on_base["dependencies"] = Json::array({{{"id", "test.base"}, {"min_version", "1.0.0"}}});
    install(Document("test.base"));
    install(mid);
    install(leaf);
    install(needs);
    install(old);
    install(on_base);
    install(Document("test.blocker"));

    store.SetEnabled("test.battle", true);
    auto plan = store.PlanEnable("test.leaf");
    Check(plan.missing.empty(), "installed transitive dependencies reported as missing");
    Check(contains(plan.enable, "test.base") && contains(plan.enable, "test.mid") &&
          plan.enable.size() == 2, "disabled transitive dependencies were not planned together");
    Check(names(plan.disable) == std::vector<std::string>{"test.battle"},
          "conflicting enabled MOD was not planned for disabling");
    Check(plan.disable[0].detail.find("leaf battle") != std::string::npos,
          "conflict reason missing from disable plan");
    store.EnableWithPlan("test.leaf");
    auto listed = store.List();
    const auto find = [&](const auto& list, std::string_view id) {
        return std::find_if(list.begin(), list.end(), [&](const auto& mod) { return mod.manifest.id == id; });
    };
    Check(!find(listed, "test.battle")->enabled && find(listed, "test.base")->enabled &&
          find(listed, "test.mid")->enabled && find(listed, "test.leaf")->enabled,
          "EnableWithPlan did not disable the conflict and enable dependencies");
    Check(store.Active("pal4_rw_11").size() == 3, "EnableWithPlan left wrong active set");

    plan = store.PlanEnable("test.needs");
    Check(plan.missing.size() == 1 && plan.missing[0].id == "test.absent" &&
          plan.missing[0].detail.find("test.absent") != std::string::npos,
          "missing dependency was not reported by PlanEnable");
    Rejects([&] { store.EnableWithPlan("test.needs"); }, "EnableWithPlan accepted a missing dependency");
    plan = store.PlanEnable("test.old");
    Check(plan.missing.size() == 1 && plan.missing[0].id == "test.base" &&
          plan.missing[0].detail.find("1.0.0") != std::string::npos,
          "outdated dependency was not reported by PlanEnable");
    Rejects([&] { store.EnableWithPlan("test.old"); }, "EnableWithPlan accepted an outdated dependency");
    Check(!find(store.List(), "test.needs")->enabled && !find(store.List(), "test.old")->enabled,
          "rejected dependency plans changed state");

    store.EnableWithPlan("test.onbase");
    transport->documents[mods::kOfficialConflictsUrl] = Json{{"schema", 1}, {"entries", Json::array({
        {{"id", "base-blocker"}, {"mods", Json::array({"test.base", "test.blocker"})}, {"reason", "base blocker"}},
    })}}.dump();
    store.ReadConflicts();
    plan = store.PlanEnable("test.blocker");
    const auto disabled = names(plan.disable);
    Check(contains(disabled, "test.base") && contains(disabled, "test.mid") &&
          contains(disabled, "test.leaf") && contains(disabled, "test.onbase"),
          "dependents of a conflicting MOD were not planned for disabling");
    store.EnableWithPlan("test.blocker");
    listed = store.List();
    Check(!find(listed, "test.base")->enabled && !find(listed, "test.mid")->enabled &&
          !find(listed, "test.leaf")->enabled && !find(listed, "test.onbase")->enabled &&
          find(listed, "test.blocker")->enabled, "cascade disabling failed");
    Check(store.Active("pal4_rw_11").size() == 1, "cascade disable left unexpected active MODs");
}

void TestPublishedCatalog(const std::string& url, const fs::path& previous_package) {
    Fixture fixture;
    mods::Store store(fixture.root);
    const auto entries = store.ReadCatalog(url);
    Check(!entries.empty(), "Published catalog is empty");
    const auto graphics = std::find_if(entries.begin(), entries.end(), [](const auto& entry) {
        return entry.id == "pal4plus.graphics";
    });
    Check(graphics != entries.end() && !graphics->public_key.empty(), "Published graphics entry is missing");
    const auto release = store.InspectSource(graphics->update_url);
    Check(release.id == graphics->id && release.public_key == graphics->public_key,
          "Published feed identity does not match the catalog");

    const auto old = store.InspectPackage(previous_package);
    Check(old.id == graphics->id && old.public_key == graphics->public_key, "Incorrect signed update fixture");
    store.InstallPackage(previous_package, mods::AuthorApproval{old.id, old.public_key});
    store.SetUpdateSource(old.id, graphics->update_url);

    const auto update = store.CheckUpdate(old.id);
    Check(update.has_value(), "Published update was not detected");
    store.InstallUpdate(*update);
    const auto installed = store.List();
    Check(installed.size() == 1 && installed[0].manifest.version == update->version &&
          installed[0].update_source == graphics->update_url, "Published update was not activated");
    store.Rollback(old.id);
    Check(store.List()[0].manifest.version == old.version, "Rollback did not restore the signed version");

    Fixture fresh;
    mods::Store fresh_store(fresh.root);
    fresh_store.InstallFromCatalog(*graphics, true);
    const auto downloaded = fresh_store.List();
    Check(downloaded.size() == 1 && downloaded[0].manifest.version == update->version &&
          downloaded[0].update_source == graphics->update_url, "Catalog installation did not bind its update feed");
    std::cout << "Catalog entries: " << entries.size() << '\n'
              << "Verified package: " << update->id << " " << update->version << '\n'
              << "Confirmed install, update and rollback to " << old.version << '\n';
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 4 && std::string_view(argv[1]) == "--published-catalog") {
            TestPublishedCatalog(argv[2], fs::path(argv[3]));
            return 0;
        }
        TestInstall();
        TestBatchUpdate();
        TestDependencies();
        TestLargeDownloadProgress();
        TestProxyNeverProvisionsExecutable();
        TestHostProvisioningOnEnable();
        TestUninstall();
        TestBundleDefaults();
        TestSupportEntries();
        TestDeclaredConflicts();
        TestRegisteredConflicts();
        TestEnablePlan();
        TestRequiredHooks();
        TestSignature();
        TestUpdateDependencies();
        TestRetiredDependencies();
        TestFederatedCatalog();
        TestCatalogMigration();
        TestBoundedJobs();
        TestOfficialBundleApproval();
        TestWidescreenProviderSelection();
        TestOfficialCsResources();
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
