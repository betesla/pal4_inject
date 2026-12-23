// Shared by pinned-feed and catalog updates. All downloads live under a single
// Stage; no changes to installed versions are made while resolving the graph.
using Ids = std::set<std::string, std::less<>>;

struct UpdatePlan {
    BundledPackages packages;
    std::vector<Update> downloads;
    std::vector<std::string> sources;
    Ids required;
};

void ResolveUpdate(const Store& store, const Store::UpdateHooks& hooks,
                   const fs::path& base, const fs::path& root, const State& snapshot,
                   const Stage& stage, updater::Transport& transport, UpdatePlan& plan,
                   const Store::TransferProgress& progress) {
    const auto target = plan.downloads.front().id;
    const auto signer = plan.packages.front().second.manifest.public_key;
    auto manifests = ReadManifests(base, root, snapshot, {&plan.packages.front().second.manifest});
    Ids staged{target};
    std::optional<std::vector<CatalogEntry>> catalog;

    auto acquire = [&](const Dependency& dep) {
        const auto& id = dep.id;
        if (!staged.insert(id).second)
            throw std::runtime_error(id + " 无法满足最低版本 " + dep.min_version + "。");
        Require(staged.size() <= 1024, "MOD 更新依赖过多。");
        if (hooks.activity) hooks.activity(id);
        const auto installed = snapshot.entries.contains(id);
        const auto pinned = installed ? Record(snapshot, id).value("key", std::string{}) : std::string{};
        auto source = installed ? CurrentOfficialFeed(Record(snapshot, id).value("source", std::string{}), id)
                                : std::string{};
        auto key = pinned;
        if (source.empty()) {
            if (!catalog) catalog = store.ReadCatalog(kOfficialCatalogUrl);
            const auto entry = std::find_if(catalog->begin(), catalog->end(),
                [&](const auto& e) { return e.id == id; });
            if (entry == catalog->end())
                throw std::runtime_error("官方目录中未找到依赖 " + id + "，请先手动安装。");
            source = entry->update_url;
            key = entry->public_key;
            if (installed && key != pinned)
                throw std::runtime_error(id + " 的作者公钥已变化，请先单独确认更新。");
            if (!installed && (key.empty() || key != signer) &&
                (!hooks.approve || !hooks.approve(*entry)))
                throw std::runtime_error("未确认新增依赖 " + id + " 的作者，请先单独安装。");
        }
        auto release = ReadUpdate(transport, source, id, key);
        if (updater::IsNewerVersion(dep.min_version, release.version))
            throw std::runtime_error(id + " 更新源版本 " + release.version + " 低于要求的 " + dep.min_version);
        auto package = DownloadVerified(base, stage, transport, release, key, progress, plan.packages.size());
        manifests[id] = package.second.manifest;
        plan.packages.push_back(std::move(package));
        plan.downloads.push_back(std::move(release));
        plan.sources.push_back(std::move(source));
    };

    // Re-evaluate reachability after a replacement: the new manifest may add
    // or drop children. Each retry stages a distinct ID, even in cyclic graphs.
    for (;;) {
        std::vector<std::string> pending{target};
        plan.required = {target};
        std::optional<Dependency> missing;
        for (std::size_t i = 0; i < pending.size() && !missing; ++i) {
            for (const auto& dep : manifests.at(pending[i]).dependencies) {
                const auto it = manifests.find(dep.id);
                if (it == manifests.end() || updater::IsNewerVersion(dep.min_version, it->second.version)) {
                    missing = dep;
                    break;
                }
                if (plan.required.insert(dep.id).second) pending.push_back(dep.id);
            }
        }
        if (!missing) break;
        acquire(*missing);
    }
    // A later version constraint may have replaced a parent and dropped a
    // previously staged child. Only commit packages in the final graph.
    for (auto i = plan.packages.size(); i-- > 1;) {
        if (plan.required.contains(plan.downloads[i].id)) continue;
        plan.packages.erase(plan.packages.begin() + i);
        plan.downloads.erase(plan.downloads.begin() + i);
        plan.sources.erase(plan.sources.begin() + i);
    }
    if (hooks.activity) hooks.activity({});
    // A previously disabled dependency must not be activated from a damaged
    // on-disk package. Staged payloads were already verified in full.
    for (const auto& id : plan.required) {
        if (staged.contains(id)) continue;
        const auto existing = ReadInstalled(base, root, snapshot, id, true);
        if (!existing.error.empty()) throw std::runtime_error(id + "：" + existing.error);
    }
}

std::vector<Update> DownloadAndInstall(const Store& store, const Store::UpdateHooks& hooks,
    const fs::path& base, const fs::path& root, updater::Transport& transport,
    const Update& update, std::string_view key, std::string_view source, bool trust_new_key,
    bool require_newer, const Store::EnsureHost& ensure_host, const Store::TransferProgress& progress) {
    const auto snapshot = LoadState(base, root);
    const bool installed = snapshot.entries.contains(update.id);
    if (require_newer) {
        const auto& record = Record(snapshot, update.id);
        Require(record.value("key", std::string{}) == key &&
                CurrentOfficialFeed(record.value("source", std::string{}), update.id) == source,
                "MOD 更新源已变化，请重新检查。");
    }
    Stage stage(base, root);
    UpdatePlan plan;
    plan.packages.push_back(DownloadVerified(base, stage, transport, update, key, progress, 0));
    plan.sources.emplace_back(source);
    plan.downloads.push_back(update);
    const bool upgrading = installed && updater::IsNewerVersion(update.version,
        Record(snapshot, update.id).at("version").get<std::string>());
    if (upgrading && !plan.packages.front().second.manifest.dependencies.empty())
        ResolveUpdate(store, hooks, base, root, snapshot, stage, transport, plan, progress);

    if (progress) progress(Store::TransferPhase::installing, update.size, update.size);
    StoreLock lock(base, root);
    auto state = LoadState(base, root);
    Require(state.order == snapshot.order && state.entries == snapshot.entries,
            "下载期间 MOD 列表已变化，请重新检查更新。");
    if (plan.required.empty()) {
        const auto& [payload, verified] = plan.packages.front();
        Promote(base, root, payload, verified, state, trust_new_key, require_newer, ensure_host);
        state.entries.at(update.id)["source"] = source;
        SaveState(root, state);
        return plan.downloads;
    }

    const bool enable = Record(snapshot, update.id).at("enabled").get<bool>();
    std::vector<std::optional<fs::path>> destinations;
    std::vector<const Manifest*> replacements;
    for (std::size_t i = 0; i < plan.packages.size(); ++i) {
        const auto& item = plan.packages[i].second;
        const auto& id = item.manifest.id;
        // New dependency keys were checked individually, not via the target's
        // trust flag. Existing IDs must match their own pinned key.
        const bool fresh = !snapshot.entries.contains(id);
        destinations.push_back(PreparePromotion(base, root, item, state,
            i == 0 ? trust_new_key : fresh, i == 0 ? require_newer : !fresh));
        replacements.push_back(&item.manifest);
        auto& record = Record(state, id);
        record["source"] = plan.sources[i];
        if (fresh) record["enabled"] = false;
    }
    Require(state.order.size() <= 1024, "安装依赖后 MOD 数量超出限制。");
    if (enable) for (const auto& id : plan.required) Record(state, id)["enabled"] = true;
    RetireMergedPackages(base, root, state, replacements);
    const auto manifests = ReadManifests(base, root, state, replacements);
    ArrangePriority(state, manifests);
    CheckAffectedDependents(state, manifests, plan.required);
    const auto conflicts = CachedConflicts(base, root);
    for (const auto& id : plan.required) {
        if (!Record(state, id).at("enabled").get<bool>()) continue;
        for (const auto& [other, manifest] : manifests) {
            if (id == other || !Record(state, other).at("enabled").get<bool>()) continue;
            if (auto issue = ConflictMessage(manifests.at(id), manifest, conflicts))
                throw std::runtime_error(*issue);
        }
    }
    if (enable && ensure_host) ensure_host();
    CommitPackages(root, state, plan.packages, destinations);
    return plan.downloads;
}
