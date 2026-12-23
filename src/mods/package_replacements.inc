// A publisher may fold their own *previous direct content dependencies* into
// a new version. Never interpret "replaces" as an arbitrary uninstall list.
fs::path ArchiveDirectory(const fs::path& root, const std::string& owner,
                          const std::string& version, const std::string& child) {
    return VersionDirectory(root, owner, version).parent_path()
        / (".merged-" + version) / fs::path(child);
}

void RetireMergedPackages(const fs::path& base, const fs::path& root, State& state,
                          const std::vector<const Manifest*>& incoming) {
    for (const auto* mod : incoming) {
        if (mod->replaces.empty() || mod->public_key.empty()) continue;
        auto& owner = Record(state, mod->id);
        const auto previous = owner.value("previous", std::string{});
        if (previous.empty()) continue;
        const auto old = ReadManifest(base, VersionDirectory(root, mod->id, previous), false).manifest;
        if (old.id != mod->id || old.version != previous || old.public_key != mod->public_key) continue;
        const auto manifests = ReadManifests(base, root, state, incoming);
        // If any installed manifest is unreadable, do not assume it has no references.
        if (manifests.size() != state.order.size()) continue;
        const auto original = state.order;
        for (const auto& id : mod->replaces) {
            if (!state.entries.contains(id) ||
                std::none_of(old.dependencies.begin(), old.dependencies.end(),
                    [&](const auto& dep) { return dep.id == id; }) ||
                std::any_of(incoming.begin(), incoming.end(),
                    [&](const auto* candidate) { return candidate->id == id; })) continue;
            const auto& child = manifests.at(id);
            if (child.kind != "content" || child.public_key != mod->public_key) continue;
            const bool shared = std::any_of(manifests.begin(), manifests.end(), [&](const auto& pair) {
                const auto& deps = pair.second.dependencies;
                return std::any_of(deps.begin(), deps.end(), [&](const auto& dep) { return dep.id == id; });
            });
            if (shared) continue;
            Require(!updater::IsGameRunning(base), "请退出游戏后再合并旧版资源包。");
            const auto from = VersionDirectory(root, id, child.version).parent_path();
            const auto to = ArchiveDirectory(root, mod->id, previous, id);
            CheckPath(base, from);
            CheckPath(base, to);
            state.moves.emplace_back(from, to);
            owner["merged"][id] = {{"record", Record(state, id)}, {"version", previous},
                {"index", std::find(original.begin(), original.end(), id) - original.begin()}};
            state.entries.erase(id);
            std::erase(state.order, id);
        }
    }
}

void RestoreMergedPackages(const fs::path& base, const fs::path& root, State& state, const Manifest& old) {
    auto& owner = Record(state, old.id);
    if (!owner.contains("merged")) return;
    auto& merged = owner.at("merged");
    Require(merged.is_object() && merged.size() <= 128, "旧版依赖备份索引无效。");
    std::vector<std::string> restored;
    // Restore original priority independent of declaration order.
    std::vector<std::pair<std::size_t, std::string>> slots;
    for (const auto& dep : old.dependencies)
        if (merged.contains(dep.id))
            slots.emplace_back(merged.at(dep.id).at("index").get<std::size_t>(), dep.id);
    std::sort(slots.begin(), slots.end());
    for (const auto& [index, id] : slots) {
        if (state.entries.contains(id)) continue;
        const auto& backup = merged.at(id);
        if (backup.at("version") != old.version) continue;
        const auto& saved = backup.at("record");
        const auto version = saved.at("version").get<std::string>();
        const auto prev = saved.value("previous", std::string{});
        const auto source = saved.value("source", std::string{});
        Require(!old.public_key.empty() && saved.at("key") == old.public_key &&
                saved.at("enabled").is_boolean() && (prev.empty() || ValidVersion(prev)) &&
                (source.empty() || updater::IsHttpsUrl(source)), "旧版依赖备份记录无效。");
        const auto from = ArchiveDirectory(root, old.id, old.version, id);
        const auto to = VersionDirectory(root, id, version).parent_path();
        CheckPath(base, from);
        CheckPath(base, to);
        state.moves.emplace_back(from, to);
        state.entries[id] = saved;
        if (owner.at("enabled").get<bool>()) Record(state, id)["enabled"] = true;
        const auto pos = std::min(state.order.size(), index);
        state.order.insert(state.order.begin() + pos, id);
        const auto item = ReadInstalled(base, root, state, id, true);
        if (!item.error.empty() || item.manifest.kind != "content")
            throw std::runtime_error("旧版资源包备份校验失败：" + id);
        restored.push_back(id);
    }
    Require(state.order.size() <= 1024, "回滚后 MOD 数量超出限制。");
    for (const auto& id : restored) {
        if (Record(state, id).at("enabled").get<bool>())
            CheckConflicts(base, root, state, ReadInstalled(base, root, state, id, false).manifest,
                           CachedConflicts(base, root));
        merged.erase(id);
    }
    if (merged.empty()) owner.erase("merged");
}
