#pragma once

#include "../mods/store.h"
#include "transfer_control.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace pal4::inject::launcher {

struct CatalogBatchItem {
    mods::CatalogEntry entry;
    bool trust_new_key = false;

    const std::string& Name() const { return entry.name.empty() ? entry.id : entry.name; }
    void Apply(mods::Store& store, const mods::Store::TransferProgress& progress) const {
        store.InstallFromCatalog(entry, trust_new_key, progress);
    }
};

struct UpdateBatchItem {
    mods::Update entry;
    std::string name;

    const std::string& Name() const { return name.empty() ? entry.id : name; }
    void Apply(mods::Store& store, const mods::Store::TransferProgress& progress) const {
        // Re-read the pinned feed and verify the selected version and hash just
        // like a single update. Never turn an update into a new catalog install.
        store.InstallUpdate(entry, progress);
    }
};

// Snapshot the UI's completed checks. Visit installed dependencies first, but
// never change the player's load order or fetch a dependency that isn't installed.
inline std::vector<UpdateBatchItem> PendingModUpdates(
    const std::vector<mods::Installed>& installed,
    const std::unordered_map<std::string, mods::Update>& updates) {
    std::vector<UpdateBatchItem> items;
    std::unordered_map<std::string, const mods::Installed*> eligible;
    for (const auto& row : installed) {
        const auto& mod = row.manifest;
        const auto it = updates.find(mod.id);
        if (row.error.empty() && !row.update_source.empty() && it != updates.end() &&
            it->second.id == mod.id && update::IsNewerVersion(it->second.version, mod.version))
            eligible.emplace(mod.id, &row);
    }
    const auto visit = [&](auto&& self, const std::string& id) -> void {
        const auto it = eligible.find(id);
        if (it == eligible.end()) return;
        const auto& mod = it->second->manifest;
        eligible.erase(it); // Also bounds traversal of broken legacy cycles.
        for (const auto& dependency : mod.dependencies) self(self, dependency.id);
        items.push_back({updates.at(id), mod.name});
    };
    for (const auto& row : installed) visit(visit, row.manifest.id);
    return items;
}

struct ModBatchResult {
    std::vector<std::string> completed;
    std::vector<std::string> failures;
    std::size_t skipped = 0;
    std::size_t remaining = 0;
    bool cancelled = false;
};

// Each successful installation is committed independently. A later error must
// not hide earlier successes or keep an unrelated update from running.
template<class Item, class Report>
ModBatchResult RunModBatch(const std::vector<Item>& items, mods::Store& store,
                           TransferControl& control, Report report) {
    using Phase = mods::Store::TransferPhase;
    ModBatchResult result;
    for (std::size_t index = 0; index < items.size(); ++index) {
        const auto& item = items[index];
        const auto progress = [&](Phase phase, std::uint64_t downloaded, std::uint64_t total) {
            report(item.Name(), index + 1, items.size(), phase, downloaded, total);
            if (phase != Phase::downloading) control.Checkpoint();
        };
        try {
            progress(Phase::downloading, 0, 0);
            control.Checkpoint();
            item.Apply(store, progress);
            result.completed.push_back(item.entry.id);
        } catch (const TransferSkipped&) {
            ++result.skipped;
        } catch (const TransferCancelled&) {
            result.cancelled = true;
            result.remaining = items.size() - index;
            break;
        } catch (const std::exception& error) {
            result.failures.push_back(item.Name() + "：" + error.what());
        }
    }
    return result;
}

}  // namespace pal4::inject::launcher
