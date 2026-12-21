#include "../src/launcher/catalog_groups.h"
#include "../src/launcher/mod_feed_refresh.h"
#include "../src/launcher/mod_batch.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

namespace mods = pal4::mods;
using pal4::inject::launcher::GroupCatalog;
using pal4::inject::launcher::ModFeedRefresh;
using namespace std::chrono_literals;

void Check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename Predicate>
void Until(Predicate predicate, const char* message) {
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!predicate()) {
        Check(std::chrono::steady_clock::now() < deadline, message);
        std::this_thread::sleep_for(1ms);
    }
}

mods::Installed Installed(const std::string& id) {
    mods::Installed row;
    row.manifest.id = id;
    row.manifest.version = "1.0.0";
    row.manifest.public_key = "test-key";
    row.update_source = "https://mods.invalid/" + id + ".json";
    return row;
}

mods::CatalogEntry Entry(const mods::Installed& row) {
    mods::CatalogEntry entry;
    entry.id = row.manifest.id;
    entry.update_url = row.update_source;
    entry.public_key = row.manifest.public_key;
    return entry;
}

class Harness {
    std::mutex mutex_;
    std::condition_variable ready_;
    std::map<std::string, std::size_t> calls_;
    std::size_t active_ = 0;
    std::size_t peak_ = 0;
    bool blocked_ = true;

    mods::Update Fetch(const mods::CatalogEntry& entry) {
        std::unique_lock lock(mutex_);
        auto attempt = ++calls_[entry.id];
        peak_ = std::max(peak_, ++active_);
        ready_.wait(lock, [this] { return !blocked_; });
        --active_;
        if (entry.id == "test.fails" && attempt == 1) throw std::runtime_error("offline");
        return {.id = entry.id, .version = "2.0.0", .url = entry.update_url, .size = 730 + attempt};
    }

public:
    std::vector<mods::Installed> installed;
    std::unordered_map<std::string, mods::Update> updates;
    ModFeedRefresh refresh{[this](const mods::CatalogEntry& entry) { return Fetch(entry); }};

    ~Harness() { Release(); }

    void Release() {
        {
            std::lock_guard lock(mutex_);
            blocked_ = false;
        }
        ready_.notify_all();
    }

    std::size_t Peak() {
        std::lock_guard lock(mutex_);
        return peak_;
    }

    std::size_t Calls(const std::string& id) {
        std::lock_guard lock(mutex_);
        return calls_[id];
    }

    void FinishChecks() {
        Until([&] {
            refresh.Poll(installed, updates);
            return !refresh.Checking();
        }, "installed MOD checks did not finish");
    }
};

void TestBoundedChecksAndCatalogSharing() {
    Harness fixture;
    for (int i = 0; i < 9; ++i)
        fixture.installed.push_back(Installed("test.batch" + std::to_string(i)));

    auto visible = Entry(fixture.installed.front());
    fixture.refresh.Check(fixture.installed);
    fixture.refresh.Poll(fixture.installed, fixture.updates);
    Until([&] { return fixture.Peak() >= 4; }, "four installed MOD checks never started");
    Check(fixture.refresh.Checking() && fixture.refresh.Total() == 9 && fixture.refresh.Done() == 0,
          "installed check progress is incorrect");

    Check(!fixture.refresh.Lookup(visible, true), "pending feed reported a release");
    fixture.refresh.RefreshCatalog();
    fixture.Release();
    fixture.FinishChecks();
    Check(fixture.Peak() == 4 && fixture.refresh.Done() == 9 && fixture.updates.size() == 9 &&
          fixture.refresh.Failures() == 0, "installed MOD checks exceeded the limit or lost queued work");

    const auto* release = fixture.refresh.Lookup(visible, true);
    Check(release && release->size == 731 && release->version == "2.0.0" &&
          fixture.Calls(visible.id) == 1, "visible catalog row did not reuse its installed check");
}

void TestFailureIsolationAndRefreshRetry() {
    Harness fixture;
    fixture.installed = {Installed("test.fails"), Installed("test.ok")};
    const auto bad = Entry(fixture.installed.front());
    const auto good = Entry(fixture.installed.back());
    Check(!fixture.refresh.Lookup(bad, true), "visible uncached feed reported a release");
    Until([&] { return fixture.Calls(bad.id) == 1; }, "visible row did not start a metadata request");

    fixture.refresh.Check(fixture.installed);
    fixture.refresh.Poll(fixture.installed, fixture.updates);
    fixture.Release();
    fixture.FinishChecks();
    Check(fixture.refresh.Failures() == 1 && !fixture.updates.contains(bad.id) &&
          fixture.updates.contains(good.id), "one failed request affected another MOD");
    Check(!fixture.refresh.Lookup(bad, true) && fixture.refresh.Lookup(good, true) &&
          fixture.Calls(bad.id) == 1, "failed feed was not shared or was retried without a refresh");

    fixture.refresh.RefreshCatalog();
    Until([&] {
        fixture.refresh.Poll(fixture.installed, fixture.updates);
        return fixture.refresh.Lookup(bad, true) != nullptr;
    }, "catalog refresh did not retry the failed feed");
    Check(fixture.Calls(bad.id) == 2, "refresh issued duplicate retries for the same catalog row");
}

void TestStaleInstalledResults() {
    Harness fixture;
    fixture.installed = {Installed("test.source"), Installed("test.version"), Installed("test.key")};
    fixture.refresh.Check(fixture.installed);
    fixture.refresh.Poll(fixture.installed, fixture.updates);
    Until([&] { return fixture.Peak() == 3; }, "stale-check requests did not start");

    auto& source = fixture.installed[0];
    source.update_source = "https://other.invalid/release.json";
    fixture.installed[1].manifest.version = "1.1.0";
    fixture.installed[2].manifest.public_key = "different-key";
    fixture.Release();
    fixture.FinishChecks();

    Check(fixture.updates.empty() && fixture.refresh.Failures() == 0,
          "old update results were applied to a changed update source, version, or pinned key");
    const auto moved = Entry(source);
    Check(!fixture.refresh.Lookup(moved, false), "new feed URL reused an old feed's metadata");
    const auto rekeyed = Entry(fixture.installed[2]);
    Check(!fixture.refresh.Lookup(rekeyed, false), "new pinned key reused old feed metadata");
}

void TestResetDiscardsPreviousGameWork() {
    Harness fixture;
    for (int i = 0; i < 5; ++i)
        fixture.installed.push_back(Installed("test.reset" + std::to_string(i)));
    const auto entry = Entry(fixture.installed.front());
    fixture.refresh.Check(fixture.installed);
    fixture.refresh.Poll(fixture.installed, fixture.updates);
    Until([&] { return fixture.Peak() >= 4; }, "previous game's requests did not start");

    fixture.refresh.Reset();
    Check(!fixture.refresh.Checking() && fixture.refresh.Total() == 0 &&
          fixture.refresh.Done() == 0 && fixture.refresh.Failures() == 0,
          "switching games did not reset installed check progress");
    fixture.installed.resize(1);
    fixture.refresh.Check(fixture.installed);
    fixture.Release();
    fixture.FinishChecks();

    const auto* release = fixture.refresh.Lookup(entry, false);
    Check(release && release->size == 732 && fixture.Calls(entry.id) == 2 &&
          fixture.updates.at(entry.id).size == 732 && fixture.updates.size() == 1 &&
          fixture.Calls("test.reset4") == 0,
          "previous game's active or queued results leaked into the current game");
}

void TestSizedAndHiddenRowsDoNotFetch() {
    std::map<std::string, std::size_t> calls;
    std::mutex mutex;
    const auto sized = [] {
        auto entry = Entry(Installed("test.sized"));
        entry.download_size = 888;
        return entry;
    }();
    const auto hidden = Entry(Installed("test.hidden"));
    {
        ModFeedRefresh refresh{[&](const mods::CatalogEntry& entry) {
            std::lock_guard lock(mutex);
            ++calls[entry.id];
            return mods::Update{.id = entry.id, .version = "2.0.0", .size = 731};
        }};
        Check(!refresh.Lookup(sized, true) && !refresh.Lookup(hidden, false),
              "catalog-only or invisible row unexpectedly found live feed details");
    }
    Check(calls.empty(), "catalog row with a download size or hidden row requested live feed details");
}

void TestPendingModUpdates() {
    using pal4::inject::launcher::PendingModUpdates;
    auto addon = Installed("test.addon");
    addon.enabled = true;
    addon.manifest.name = "Addon";
    addon.manifest.dependencies.push_back({"test.base", "1.0.0"});
    auto base = Installed("test.base");
    auto broken = Installed("test.broken");
    broken.error = "invalid manifest";
    auto local = Installed("test.local");
    local.update_source.clear();
    const std::vector<mods::Installed> rows{addon, Installed("test.current"), broken, local, base,
                                            Installed("test.unchecked"), Installed("test.mismatch")};
    std::unordered_map<std::string, mods::Update> releases;
    for (const auto& row : rows)
        releases.emplace(row.manifest.id, mods::Update{row.manifest.id, "2.0.0"});
    releases.erase("test.unchecked");
    releases.at("test.current").version = "1.0.0";
    releases.at("test.mismatch").id = "test.base";
    releases.emplace("test.not-installed", mods::Update{"test.not-installed", "3.0.0"});
    const auto batch = PendingModUpdates(rows, releases);
    Check(batch.size() == 2 && batch[0].entry.id == "test.base" && batch[1].entry.id == "test.addon",
          "update all missed a disabled dependency, changed order or accepted a stale update");
    Check(batch[0].Name() == "test.base" && batch[1].Name() == "Addon" && rows.front().manifest.id == "test.addon",
          "batch labels or installed priority changed");
    releases.clear();
    Check(PendingModUpdates(rows, releases).empty() && batch[0].entry.version == "2.0.0",
          "update queue was not a stable snapshot");
    base.manifest.dependencies.push_back({"test.addon", "1.0.0"});
    for (const auto& item : batch) releases.emplace(item.entry.id, item.entry);
    Check(PendingModUpdates({base, addon}, releases).size() == 2, "legacy cycle lost or repeated an update");
}

void TestCatalogAuthorGroups() {
    const std::vector<mods::CatalogEntry> entries = {
        {.id = "test.zulu.first", .author = "Zulu", .public_key = "key-a"},
        {.id = "test.unknown.first", .public_key = "key-a"},
        {.id = "test.alpha", .author = "Alpha", .public_key = "key-a"},
        {.id = "test.zulu.second", .author = "Zulu", .public_key = "key-b"},
        {.id = "test.unknown.second", .public_key = "key-c"},
    };
    const mods::CatalogEntry source{
        .id = "test.alpha", .author = "Alpha", .update_url = "https://source.invalid/mod.json",
        .public_key = "key-d",
    };
    using Pointers = std::vector<const mods::CatalogEntry*>;

    const auto groups = GroupCatalog(entries);
    Check(groups.size() == 3 && groups[0].author == "Zulu" &&
          groups[1].author.empty() && groups[2].author == "Alpha",
          "catalog author groups did not retain order of first appearance");
    Check(groups[0].entries == Pointers{&entries[0], &entries[3]} &&
          groups[1].entries == Pointers{&entries[1], &entries[4]} &&
          groups[2].entries == Pointers{&entries[2]},
          "catalog entries were reordered or grouped by key rather than author display name");

    const auto with_source = GroupCatalog(entries, &source);
    Check(with_source.size() == 3 && with_source[0].author == "Alpha" &&
          with_source[0].entries == Pointers{&source, &entries[2]} &&
          with_source[1].author == "Zulu" && with_source[2].author.empty(),
          "manual source did not lead the grouping or lost a duplicate catalog ID");

    auto links = entries;
    links[0].homepage = links[3].homepage = "https://example.org/zulu";
    links[1].homepage = "https://example.org/anonymous";
    const auto profiles = GroupCatalog(links);
    Check(profiles[0].Homepage() && *profiles[0].Homepage() == links[0].homepage &&
          !profiles[1].Homepage() && !profiles[2].Homepage(), "legacy author homepage selection failed");
    links[3].homepage = "https://example.org/project";
    Check(!profiles[0].Homepage(), "ambiguous project URLs were promoted to an author profile");
    links[3].author_homepage = "https://example.org/registered";
    Check(profiles[0].Homepage() && *profiles[0].Homepage() == links[3].author_homepage,
          "registered profile did not take precedence over MOD links");
    links[0].author_homepage = "https://example.org/namesake";
    Check(!profiles[0].Homepage(), "namesakes with distinct registered profiles shared one link");

    Check(GroupCatalog({}).empty(), "empty catalog produced an author group");
    const auto source_only = GroupCatalog({}, &source);
    Check(source_only.size() == 1 && source_only[0].author == "Alpha" &&
          source_only[0].entries == Pointers{&source}, "manual source was lost when the catalog was empty");
}

}  // namespace

int main() {
    try {
        TestBoundedChecksAndCatalogSharing();
        TestFailureIsolationAndRefreshRetry();
        TestStaleInstalledResults();
        TestResetDiscardsPreviousGameWork();
        TestSizedAndHiddenRowsDoNotFetch();
        TestCatalogAuthorGroups();
        TestPendingModUpdates();
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
