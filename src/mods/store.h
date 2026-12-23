#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

#include "nlohmann/json.hpp"

namespace pal4::inject::update {
class Transport;
}

namespace pal4::inject {
enum class HookId : std::uint8_t;
}

namespace pal4::mods {

struct File {
    std::string path;
    std::uint64_t size = 0;
    std::string sha256;
};

struct PatchRange {
    std::string build;
    std::uint32_t rva = 0;
    std::uint32_t size = 0;
};

struct ModSupport {
    std::string url;
    std::string description;
    std::string image;
};

enum class LoadOrder { unspecified, before, after };

struct Dependency {
    std::string id;
    std::string min_version;
    LoadOrder order = LoadOrder::unspecified;
};

struct Manifest {
    std::string id;
    std::string name;
    std::string version;
    std::string author;
    std::string description;
    std::string homepage;
    std::string kind;
    std::string feature;
    std::string entry;
    std::string public_key;
    std::string update_url;
    std::vector<std::string> supports;
    std::vector<std::string> conflicts;
    std::vector<Dependency> dependencies;
    std::vector<std::string> replaces;
    std::vector<std::string> claims;
    std::vector<PatchRange> patch_ranges;
    std::optional<std::vector<pal4::inject::HookId>> required_hooks;
    std::vector<File> files;
    std::optional<ModSupport> feedback;
    std::optional<ModSupport> sponsor;
    nlohmann::json panel = nlohmann::json::array();
    bool default_enabled = false;
};

struct Installed {
    Manifest manifest;
    std::filesystem::path directory;
    bool enabled = false;
    std::string previous_version;
    std::string update_source;
    nlohmann::json settings = nlohmann::json::object();
    std::string error;
    std::string dependency_issue;
    std::string conflict_issue;
};

struct Update {
    std::string id;
    std::string version;
    std::string url;
    std::uint64_t size = 0;
    std::string sha256;
    std::string notes;
};

struct AuthorApproval {
    std::string id;
    std::string public_key;
};

struct CatalogEntry {
    std::string id;
    std::string name;
    std::string version;
    std::string author;
    std::string description;
    std::string homepage;
    std::string update_url;
    std::string public_key;
    std::optional<std::uint64_t> download_size;
    std::string author_homepage;  // Registry profile, distinct from the MOD's project page.
};

struct PlanItem {
    std::string id;
    std::string name;
    std::string detail;
};

struct EnablePlan {
    // Enabled MODs that conflict with the target or its dependencies and must
    // be disabled before the target can be enabled.
    std::vector<PlanItem> disable;
    // Installed, currently disabled dependencies to enable together.
    std::vector<std::string> enable;
    // Dependencies that are not installed or whose installed version is too low.
    std::vector<PlanItem> missing;
};

struct ConflictGroup {
    std::string id;
    std::vector<std::string> mods;
    std::string reason;
};

Manifest ParseManifest(std::string_view json);
bool IsCompatible(const Manifest& manifest, std::string_view build_id) noexcept;
bool HasConflict(const Manifest& first, const Manifest& second) noexcept;
bool ListedConflict(std::string_view first, std::string_view second,
                    const std::vector<ConflictGroup>& registered) noexcept;
bool HasConflict(const Manifest& first, const Manifest& second,
                 const std::vector<ConflictGroup>& registered) noexcept;
// Empty when first can be placed immediately above second.
std::string PriorityOrderError(const Manifest& first, const Manifest& second);

class Store {
public:
    using EnsureHost = std::function<void()>;
    enum class TransferPhase { downloading, verifying, extracting, installing };
    using TransferProgress = std::function<void(TransferPhase, std::uint64_t downloaded, std::uint64_t total)>;

    explicit Store(std::filesystem::path game_root,
                   std::shared_ptr<pal4::inject::update::Transport> transport = {},
                   EnsureHost ensure_host = {});
    static Store ForGame(const std::filesystem::path& executable,
                         const std::filesystem::path& manager_directory);
    static Store ForGame(const std::filesystem::path& executable,
                         const std::filesystem::path& manager_directory,
                         std::shared_ptr<pal4::inject::update::Transport> transport);

    std::vector<Installed> List() const;
    std::vector<Installed> Active(std::string_view build_id) const;
    void SetEnabled(std::string_view id, bool enabled);
    // Preflight for enabling a MOD from the launcher: lists conflicting enabled
    // MODs to disable, dependencies to enable together, and missing dependencies.
    EnablePlan PlanEnable(std::string_view id) const;
    // Applies the plan from PlanEnable atomically. Fails when a dependency is
    // missing or the resulting selection would still conflict.
    void EnableWithPlan(std::string_view id);
    // Clears every MOD's enabled flag at once; dependencies and settings stay.
    void DisableAll();
    void Move(std::string_view id, int offset);
    void Rollback(std::string_view id);
    void Uninstall(std::string_view id, bool purge_settings = false);
    std::string ReadSupportImage(std::string_view id, std::string_view version, std::string_view path) const;
    nlohmann::json ReadSettings(std::string_view id) const;
    void WriteSettings(std::string_view id, const nlohmann::json& settings, bool merge = false);
    std::string PinnedKey(std::string_view id) const;

    Manifest InspectPackage(const std::filesystem::path& zip) const;
    void InstallPackage(const std::filesystem::path& zip, bool trust_new_native_key = false);
    void InstallPackage(const std::filesystem::path& zip, const AuthorApproval& approval);
    std::vector<Manifest> InspectBundle(const std::filesystem::path& zip) const;
    void InstallBundle(const std::filesystem::path& zip, const std::vector<AuthorApproval>& approvals = {});
    bool InstallInitialBundle(const std::filesystem::path& zip, const std::vector<AuthorApproval>& approvals);

    std::optional<Update> CheckUpdate(std::string_view id) const;
    struct UpdateHooks {
        std::function<bool(const CatalogEntry&)> approve;
        std::function<void(const std::string&)> activity;
    };
    void SetUpdateHooks(UpdateHooks hooks) { update_hooks_ = std::move(hooks); }
    // Includes dependencies committed by this update (for batch de-duplication).
    std::vector<Update> InstallUpdate(const Update& update, const TransferProgress& progress = {});
    void SetUpdateSource(std::string_view id, std::string_view https_url);
    // Optional diagnostics for skipped author sources and cached responses.
    std::vector<CatalogEntry> ReadCatalog(std::string_view https_url,
                                          std::vector<std::string>* warnings = nullptr) const;
    // Preview the last available documents without network access or writes.
    std::vector<CatalogEntry> ReadCachedCatalog(std::string_view https_url) const;
    // Fetch and cache the official conflict registry (mods/conflicts.json).
    std::vector<ConflictGroup> ReadConflicts(std::vector<std::string>* warnings = nullptr) const;
    // Last cached official conflict registry; empty when unavailable.
    std::vector<ConflictGroup> ReadCachedConflicts() const;
    Update ReadCatalogUpdate(const CatalogEntry& entry) const;
    CatalogEntry InspectSource(std::string_view https_url) const;
    void InstallFromCatalog(const CatalogEntry& entry, bool trust_new_native_key = false,
                            const TransferProgress& progress = {});

private:
    std::vector<CatalogEntry> ReadCatalogImpl(std::string_view https_url,
                                              std::vector<std::string>* warnings, bool cache_only) const;
    bool InstallBundleImpl(const std::filesystem::path& zip, const std::vector<AuthorApproval>& approvals,
                           bool only_without_state);
    std::filesystem::path game_root_;
    std::filesystem::path root_;
    std::shared_ptr<pal4::inject::update::Transport> transport_;
    EnsureHost ensure_host_;
    UpdateHooks update_hooks_;
};

}  // namespace pal4::mods
