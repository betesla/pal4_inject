#pragma once

#include "../mods/store.h"
#include "update_manifest.h"

#include <chrono>
#include <deque>
#include <future>
#include <map>
#include <tuple>
#include <unordered_map>

namespace pal4::inject::launcher {

// UI thread owns all state. Workers receive immutable feed identities, not
// references to a page, installation or catalog that might change mid-request.
class ModFeedRefresh {
    using Entry = mods::CatalogEntry;
    using Release = std::optional<mods::Update>;
    using Key = std::tuple<std::string, std::string, std::string>; // ID, URL, pinned key
    using Fetch = std::function<mods::Update(const Entry&)>;
    static constexpr std::size_t kSlots = 4;
    struct Pending {
        Key key;
        std::future<Release> job;
        bool obsolete = false;
    };

    static Key Identity(const Entry& e) { return {e.id, e.update_url, e.public_key}; }

    bool Start(const Entry& entry) {
        const auto key = Identity(entry);
        for (const auto& request : active_) {
            if (!request.obsolete && request.key == key) return true;
        }
        if (active_.size() >= kSlots) return false;
        active_.push_back({key, std::async(std::launch::async, [entry, fetch = fetch_]() -> Release {
            try {
                return fetch(entry);
            } catch (const std::exception&) {
                return {};
            }
        })});
        return true;
    }

public:
    explicit ModFeedRefresh(Fetch fetch) : fetch_(std::move(fetch)) {}

    void Reset() {
        for (auto& item : active_) item.obsolete = true;
        waiting_.clear();
        checking_.clear();
        results_.clear();
        failures_ = total_ = 0;
    }

    void Check(const std::vector<mods::Installed>& installed) {
        waiting_.clear();
        checking_.clear();
        failures_ = 0;
        for (const auto& row : installed) {
            if (!row.error.empty() || row.update_source.empty()) continue;
            const auto& m = row.manifest;
            Entry entry;
            entry.id = m.id;
            entry.update_url = row.update_source;
            entry.public_key = m.public_key;
            const auto key = Identity(entry);
            results_.erase(key);
            checking_.emplace(key, m.version);
            if (!Start(entry)) waiting_.push_back(std::move(entry));
        }
        total_ = checking_.size();
    }

    // Refresh display metadata, but do not discard ongoing installed checks.
    void RefreshCatalog() {
        results_.clear();
        for (auto& item : active_) {
            if (!checking_.contains(item.key)) item.obsolete = true;
        }
    }

    const mods::Update* Lookup(const Entry& entry, bool visible) {
        const auto it = results_.find(Identity(entry));
        if (it != results_.end()) return it->second ? &*it->second : nullptr;
        if (visible && !entry.download_size && waiting_.empty()) Start(entry);
        return nullptr;
    }

    void Poll(const std::vector<mods::Installed>& installed,
              std::unordered_map<std::string, mods::Update>& updates) {
        for (auto it = active_.begin(); it != active_.end();) {
            if (it->job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
                ++it;
                continue;
            }
            auto release = it->job.get();
            if (it->obsolete) {
                it = active_.erase(it);
                continue;
            }
            const auto check = checking_.find(it->key);
            if (check != checking_.end()) {
                const auto& [id, url, key] = it->key;
                for (const auto& row : installed) {
                    const auto& m = row.manifest;
                    if (m.id != id || m.version != check->second || m.public_key != key ||
                        row.update_source != url || !row.error.empty()) continue;
                    if (!release) ++failures_;
                    if (release && update::IsNewerVersion(release->version, m.version))
                        updates.insert_or_assign(id, *release);
                    else updates.erase(id);
                    break;
                }
                checking_.erase(check);
            }
            results_.insert_or_assign(std::move(it->key), std::move(release));
            it = active_.erase(it);
        }
        while (!waiting_.empty() && Start(waiting_.front())) waiting_.pop_front();
    }

    bool Checking() const { return !checking_.empty(); }
    std::size_t Total() const { return total_; }
    std::size_t Done() const { return total_ - checking_.size(); }
    std::size_t Failures() const { return failures_; }

private:
    Fetch fetch_;
    std::vector<Pending> active_;
    std::deque<Entry> waiting_;
    std::map<Key, std::string> checking_;
    std::map<Key, Release> results_;
    std::size_t total_ = 0;
    std::size_t failures_ = 0;
};

}  // namespace pal4::inject::launcher
