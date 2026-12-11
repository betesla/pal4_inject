#include "update_manifest.h"
#include "pal4inject/product_identity.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <windows.h>
#include <bcrypt.h>
#include "nlohmann/json.hpp"

namespace pal4::inject::update {
namespace {
using Json = nlohmann::json;
constexpr std::uint64_t kMaxPackageBytes = 3072ULL * 1024 * 1024;
constexpr std::uint64_t kMaxInstalledBytes = 6144ULL * 1024 * 1024;
constexpr std::string_view kHostAssets = "mods/host-assets/";

void Require(const bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

bool IsHash(const std::string& value) {
    return value.size() == 64 && std::all_of(value.begin(), value.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

std::uint64_t Size(const Json& object, const char* key) {
    Require(object.at(key).is_number_unsigned(), "更新清单的文件大小无效。");
    return object.at(key).get<std::uint64_t>();
}

constexpr char LowerAscii(char value) noexcept {
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value + ('a' - 'A')) : value;
}

bool EqualAsciiCase(std::string_view left, std::string_view right) noexcept {
    return std::ranges::equal(left, right, {}, LowerAscii, LowerAscii);
}

bool IsOptionalArchivePath(std::string_view path, std::string_view prefix) noexcept {
    if (!path.starts_with(prefix) || path.size() > 180 || path.find("..") != std::string_view::npos) return false;
    path.remove_prefix(prefix.size());
    auto is_initial = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '_' || c == '-';
    };
    for (;;) {
        const auto slash = path.find('/');
        const auto name = path.substr(0, slash);
        if (name.empty() || !is_initial(name.front()) || name.back() == '.' ||
            !std::ranges::all_of(name, [&](char c) { return is_initial(c) || c == '.'; })) return false;
        const auto stem = name.substr(0, name.find('.'));
        for (const auto device : {"con", "prn", "aux", "nul"}) {
            if (EqualAsciiCase(stem, device)) return false;
        }
        if (stem.size() == 4 && stem.back() >= '0' && stem.back() <= '9' &&
            (EqualAsciiCase(stem.substr(0, 3), "com") || EqualAsciiCase(stem.substr(0, 3), "lpt"))) return false;
        constexpr std::string_view temporary_suffix = ".pal4plus-new";
        if (name.size() >= temporary_suffix.size() &&
            EqualAsciiCase(name.substr(name.size() - temporary_suffix.size()), temporary_suffix)) return false;
        if (slash == std::string_view::npos) return true;
        path.remove_prefix(slash + 1);
    }
}

// Windows aliases names by case. Check both file names and every parent
// before extraction, so a path cannot be both a file and a directory.
void RecordArchivePath(std::map<std::string, std::string>& paths, const std::string& file) {
    auto key = file;
    std::ranges::transform(key, key.begin(), LowerAscii);
    for (auto slash = key.find('/'); slash != std::string::npos; slash = key.find('/', slash + 1)) {
        const auto spelling = file.substr(0, slash + 1);
        const auto directory = key.substr(0, slash);
        const auto entry = paths.try_emplace(directory, spelling).first;
        Require(entry->second == spelling, "更新清单包含冲突的目录路径。");
    }
    Require(paths.try_emplace(key, file).second, "更新清单包含重复或冲突的文件路径。");
}

File ReadFileEntry(const Json& entry) {
    return {entry.at("path").get<std::string>(), Size(entry, "size"), entry.at("sha256").get<std::string>()};
}
}  // namespace

bool ParseVersion(std::string_view text, Version* const out) noexcept {
    if (!out) return false;
    if (text.starts_with('v')) text.remove_prefix(1);
    Version parsed{};
    std::array<std::uint32_t*, 3> parts{&parsed.major, &parsed.minor, &parsed.patch};
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const auto dot = text.find('.');
        const auto part = text.substr(0, dot);
        if (part.empty() || (part.size() > 1 && part.front() == '0')) return false;
        const auto result = std::from_chars(part.data(), part.data() + part.size(), *parts[i]);
        if (result.ec != std::errc{} || result.ptr != part.data() + part.size()) return false;
        if (i == 2) {
            if (dot != std::string_view::npos) return false;
        } else {
            if (dot == std::string_view::npos) return false;
            text.remove_prefix(dot + 1);
        }
    }
    *out = parsed;
    return true;
}

bool IsNewerVersion(const std::string_view candidate, const std::string_view installed) noexcept {
    Version next{}, current{};
    return ParseVersion(candidate, &next) && ParseVersion(installed, &current) && next > current;
}

bool IsManagedPath(const std::string_view path) noexcept {
    // The legacy schema 1 included PAL4.exe. New payloads may extend only
    // the dedicated host-assets tree, never game files or user MOD state.
    return path == "d3d9.dll" || path == "pal4_inject/modhost.dll" ||
        path == kPreviousHostProxyOwnerPath || path == "PAL4.exe" ||
        path == kLauncherExecutableName || path == kPreviousLauncherExecutableName ||
        path == "pal4_inject/runtime.dll" || path == "pal4_inject/cli.exe" ||
        path == "pal4_inject/openvr_api.dll" || path == "pal4_inject/OPENVR_LICENSE.txt" ||
        path == "pal4_inject/vr_probe.exe" ||
        path == "pal4_inject/THIRD_PARTY_NOTICES.txt" ||
        path == "pal4_inject/rtx_remix_compatibility.conf" || path == "PAL4_inject.exe" ||
        path == "mods/modhost.dll" || path == "mods/cli.exe" || path == kHostProxyOwnerPath ||
        path == "mods/THIRD_PARTY_NOTICES.txt" || IsOptionalArchivePath(path, kHostAssets);
}

std::string_view LauncherFileName(const Manifest& manifest) noexcept {
    const bool renamed = std::any_of(manifest.files.begin(), manifest.files.end(), [](const File& file) {
        return file.path == kLauncherExecutableName;
    });
    return renamed ? kLauncherExecutableName : kPreviousLauncherExecutableName;
}

std::string_view HostProxyOwnerPath(const Manifest& manifest) noexcept {
    const bool current_layout = std::any_of(manifest.files.begin(), manifest.files.end(), [](const File& file) {
        return file.path == "mods/modhost.dll";
    });
    return current_layout ? kHostProxyOwnerPath : kPreviousHostProxyOwnerPath;
}

bool IsHttpsUrl(const std::string_view url) noexcept {
    if (!url.starts_with("https://")) return false;
    const auto host_end = url.find_first_of("/?#", 8);
    const auto host = url.substr(8, host_end == std::string_view::npos ? url.size() - 8 : host_end - 8);
    return !host.empty() && host.find('@') == std::string_view::npos &&
        url.find_first_of("\r\n\t ") == std::string_view::npos;
}

Manifest ParseManifest(const std::string_view text) {
    const auto json = Json::parse(text);
    const auto schema = json.at("schema_version").get<unsigned>();
    Require(schema >= 1 && schema <= 3, "不支持此更新清单格式。");
    Require(json.at("channel") == "stable" && json.at("platform") == "win32", "更新渠道或平台不匹配。");
    Manifest result{};
    result.schema_version = schema;
    result.version = json.at("version").get<std::string>();
    Version version{};
    Require(ParseVersion(result.version, &version), "更新版本号无效。");
    result.notes = json.value("notes", std::string{});
    const auto& package = json.at("package");
    result.package_name = package.at("name").get<std::string>();
    const std::string prefix = schema >= 2 ? "PAL4Plus_Host_v" : "PAL4Plus_v";
    Require(result.package_name == prefix + std::to_string(version.major) + "." +
        std::to_string(version.minor) + "." + std::to_string(version.patch) + "_win32.zip",
        "更新包名称与版本不匹配。");
    result.package_size = Size(package, "size");
    result.package_sha256 = package.at("sha256").get<std::string>();
    Require(result.package_size > 0 && result.package_size <= kMaxPackageBytes && IsHash(result.package_sha256),
        "更新包大小或校验值无效。");
    if (schema == 3 && json.contains("game_exe")) {
        const auto& entry = json.at("game_exe");
        File exe{"PAL4.exe", Size(entry, "size"), entry.at("sha256").get<std::string>()};
        Require(exe.size > 0 && exe.size <= kMaxInstalledBytes && IsHash(exe.sha256),
            "安装包附带的游戏程序校验信息无效。");
        result.game_exe = std::move(exe);
    }
    std::set<std::string> seen;
    std::map<std::string, std::string> optional_paths;
    std::uint64_t total = result.game_exe ? result.game_exe->size : 0;
    const auto count_file = [&](const File& file, bool allow_empty) {
        Require((allow_empty || file.size > 0) && file.size <= kMaxInstalledBytes && IsHash(file.sha256),
            "文件校验信息无效。");
        total += file.size;
        Require(total <= kMaxInstalledBytes, "更新包解压大小超限。");
    };
    Require(json.at("files").is_array(), "更新清单的文件列表无效。");
    bool current_payload = false;
    bool previous_payload = false;
    for (const auto& entry : json.at("files")) {
        auto file = ReadFileEntry(entry);
        const bool host_asset = file.path.starts_with(kHostAssets);
        const bool current_host_path = file.path.starts_with("mods/") && IsManagedPath(file.path) &&
            (!host_asset || schema == 3);
        const bool previous_host_path = file.path == "pal4_inject/modhost.dll" ||
            file.path == "pal4_inject/cli.exe" || file.path == "pal4_inject/THIRD_PARTY_NOTICES.txt" ||
            file.path == kPreviousHostProxyOwnerPath;
        const bool host_path = current_host_path || previous_host_path || file.path == "d3d9.dll" ||
            file.path == kLauncherExecutableName || file.path == kPreviousLauncherExecutableName;
        const bool legacy_path = IsManagedPath(file.path) && file.path != "PAL4_inject.exe" &&
            file.path != kLauncherExecutableName && !file.path.starts_with("mods/") &&
            file.path != "d3d9.dll" && file.path != "pal4_inject/modhost.dll" &&
            file.path != kPreviousHostProxyOwnerPath;
        Require(schema >= 2 ? host_path : legacy_path, "更新清单包含非托管文件。");
        current_payload |= current_host_path;
        previous_payload |= previous_host_path;
        Require(seen.insert(file.path).second, "更新清单包含重复文件。");
        if (host_asset) RecordArchivePath(optional_paths, file.path);
        count_file(file, host_asset);
        result.files.push_back(std::move(file));
    }
    Require(seen.contains(kLauncherExecutableName) != seen.contains(kPreviousLauncherExecutableName),
        "更新包必须包含一个启动器。");
    if (schema >= 2) {
        Require(!(current_payload && previous_payload), "宿主更新包不能混用 mods 和 pal4_inject 目录。");
        Require(seen.contains("d3d9.dll") &&
            seen.contains(current_payload ? "mods/modhost.dll" : "pal4_inject/modhost.dll") &&
            seen.contains(current_payload ? "mods/cli.exe" : "pal4_inject/cli.exe"), "更新包缺少必需的运行文件。");
    } else {
        Require(seen.contains("PAL4.exe") && seen.contains("pal4_inject/runtime.dll") &&
            seen.contains("pal4_inject/cli.exe"), "更新包缺少必需的运行文件。");
    }
    for (const auto& entry : json.value("remove", Json::array())) {
        const auto path = entry.get<std::string>();
        Require(schema == 1 && IsManagedPath(path) && path != "d3d9.dll" &&
            path != "pal4_inject/modhost.dll" && path != kPreviousHostProxyOwnerPath &&
            path != kLauncherExecutableName && !path.starts_with("mods/") &&
            seen.insert(path).second, "更新清单包含无效删除项。");
        result.remove.push_back(path);
    }
    return result;
}

Release ParseRelease(const std::string_view text) {
    const auto json = Json::parse(text);
    Require(!json.value("draft", false) && !json.value("prerelease", false), "跳过非正式发布版本。");
    Release result{};
    result.version = json.at("tag_name").get<std::string>();
    Version version{};
    Require(ParseVersion(result.version, &version), "发布版本号无效。");
    result.notes = json.value("body", std::string{});
    const auto& assets = json.at("assets");
    const auto& links = assets.is_array() ? assets : assets.at("links");
    for (const auto& asset : links) {
        auto name = asset.at("name").get<std::string>();
        auto url = asset.value("browser_download_url", asset.value("url", std::string{}));
        if (!IsHttpsUrl(url)) continue;
        Require(std::none_of(result.assets.begin(), result.assets.end(), [&](const auto& item) {
            return item.first == name;
        }), "发布附件名称重复。");
        if (name == "update.json") result.manifest_url = url;
        result.assets.emplace_back(std::move(name), std::move(url));
    }
    return result;
}

std::string FormatManifest(const Manifest& manifest) {
    const auto format_files = [](const std::vector<File>& files) {
        Json result = Json::array();
        for (const auto& file : files) {
            result.push_back({{"path", file.path}, {"size", file.size}, {"sha256", file.sha256}});
        }
        return result;
    };
    Json result{{"schema_version", manifest.schema_version}, {"version", manifest.version}, {"channel", "stable"}, {"platform", "win32"},
        {"notes", manifest.notes}, {"package", {{"name", manifest.package_name}, {"size", manifest.package_size},
        {"sha256", manifest.package_sha256}}}, {"files", format_files(manifest.files)}, {"remove", manifest.remove}};
    if (manifest.game_exe) {
        const auto& exe = *manifest.game_exe;
        result["game_exe"] = {{"size", exe.size}, {"sha256", exe.sha256}};
    }
    return result.dump(2);
}

std::string Sha256(const std::filesystem::path& path) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    Require(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0, "无法初始化 SHA256。");
    struct AlgorithmGuard { BCRYPT_ALG_HANDLE value; ~AlgorithmGuard() { BCryptCloseAlgorithmProvider(value, 0); } } ag{algorithm};
    BCRYPT_HASH_HANDLE hash = nullptr;
    Require(BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0, "无法创建 SHA256。");
    struct HashGuard { BCRYPT_HASH_HANDLE value; ~HashGuard() { BCryptDestroyHash(value); } } hg{hash};
    std::ifstream input(path, std::ios::binary);
    Require(input.is_open(), "无法读取待校验文件。");
    std::array<char, 65536> buffer{};
    while (input.read(buffer.data(), buffer.size()) || input.gcount()) {
        Require(BCryptHashData(hash, reinterpret_cast<PUCHAR>(buffer.data()), static_cast<ULONG>(input.gcount()), 0) >= 0,
            "SHA256 计算失败。");
    }
    Require(input.eof(), "读取待校验文件失败。");
    std::array<unsigned char, 32> digest{};
    Require(BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0, "SHA256 计算失败。");
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (const auto byte : digest) { result += hex[byte >> 4]; result += hex[byte & 15]; }
    return result;
}

void VerifyFile(const std::filesystem::path& path, const std::uint64_t size, const std::string_view hash) {
    Require(std::filesystem::is_regular_file(path) && std::filesystem::file_size(path) == size && Sha256(path) == hash,
        "下载文件或解压文件校验失败，请重新下载。");
}
}  // namespace pal4::inject::update
