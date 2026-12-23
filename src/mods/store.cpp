#include "store.h"
#include "bounded_jobs.h"
#include "catalog_urls.h"
#include "game_profile.h"
#include "panel.h"

#include "../launcher/update_client.h"
#include "../launcher/update_installer.h"
#include "pal4inject/hook_inventory.h"
#include "pal4inject/runtime_paths.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

#include <windows.h>
#include <bcrypt.h>
#include <objbase.h>

namespace pal4::mods {
namespace {

namespace fs = std::filesystem;
namespace updater = pal4::inject::update;
using Json = nlohmann::json;

constexpr std::uint64_t kMaxExpanded = 8704ULL * 1024 * 1024;
// A stored archive is slightly larger than its payload; leave room for ZIP
// headers, mod.json and mod.sig.
constexpr std::uint64_t kMaxPackage = kMaxExpanded + 64ULL * 1024 * 1024;
constexpr std::uint64_t kMaxBundleExpanded = 6144ULL * 1024 * 1024;
// Keep in sync with MEDIA_RE in sdk/tools/p4mod.py.
constexpr std::size_t kMaxDocument = 2 * 1024 * 1024;
constexpr std::size_t kMaxSupportImage = 2 * 1024 * 1024;
constexpr std::size_t kMaxEntries = 10000;
constexpr std::size_t kMaxConflictGroups = 256;
constexpr std::size_t kMaxPatchRanges = 256;
constexpr std::uint64_t kX86AddressSpace = 1ULL << 32;
constexpr std::string_view kOfficialPrefix = "pal4plus.";
constexpr std::array<std::string_view, 7> kFeatures{
    "widescreen", "graphics", "gamepad", "dialogue_volume",
    "cs_scripts", "steamvr", "four_party",
};

bool SupportsModId(std::string_view id) {
    if (!id.starts_with(kOfficialPrefix)) return true;
    const auto feature = id.substr(kOfficialPrefix.size());
    return std::find(kFeatures.begin(), kFeatures.end(), feature) != kFeatures.end();
}

void Require(bool valid, const char* message) {
    if (!valid) throw std::runtime_error(message);
}

bool ValidId(std::string_view text) {
    const auto alnum = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    const auto stem = text.substr(0, text.find('.'));
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
        (stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) &&
         stem.back() >= '1' && stem.back() <= '9')) return false;
    return !text.empty() && text.size() <= 96 && alnum(text.front()) && alnum(text.back()) &&
        text.find("..") == std::string_view::npos &&
        std::all_of(text.begin(), text.end(), [&](char c) { return alnum(c) || c == '.' || c == '-' || c == '_'; });
}

bool ValidVersion(std::string_view text) {
    updater::Version parsed{};
    return !text.starts_with('v') && updater::ParseVersion(text, &parsed);
}

int HexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

bool ValidHex(std::string_view text, std::size_t length) {
    return text.size() == length &&
        std::all_of(text.begin(), text.end(), [](char c) { return HexValue(c) >= 0; });
}

bool ReservedComponent(std::wstring_view component) {
    if (component.empty() || component.back() == L'.' || component.back() == L' ') return true;
    std::wstring stem(component.substr(0, component.find(L'.')));
    std::transform(stem.begin(), stem.end(), stem.begin(), [](wchar_t c) {
        return c >= L'a' && c <= L'z' ? static_cast<wchar_t>(c - L'a' + L'A') : c;
    });
    while (!stem.empty() && stem.back() == L' ') stem.pop_back();
    if (stem == L"CON" || stem == L"PRN" || stem == L"AUX" || stem == L"NUL") return true;
    return stem.size() == 4 && (stem.starts_with(L"COM") || stem.starts_with(L"LPT")) &&
        (std::wstring_view(L"123456789¹²³").find(stem.back()) != std::wstring_view::npos);
}

void SafeRelative(std::string_view text) {
    Require(!text.empty() && text.size() <= 800 && text.front() != '/' && text.back() != '/' &&
        text.find_first_of("\\:\"<>|?*") == std::string_view::npos &&
        std::none_of(text.begin(), text.end(), [](unsigned char c) { return c < 32 || c == 127; }),
        "无效 MOD 文件路径。");
    for (;;) {
        const auto slash = text.find('/');
        const auto component = text.substr(0, slash);
        Require(!ReservedComponent(updater::Wide(component)), "MOD 路径包含 Windows 保留名称。");
        if (slash == std::string_view::npos) break;
        text.remove_prefix(slash + 1);
    }
}

std::wstring Fold(std::wstring text) {
    if (!text.empty()) {
        std::wstring result(text.size(), L'\0');
        const auto converted = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE,
            text.data(), static_cast<int>(text.size()), result.data(), static_cast<int>(result.size()),
            nullptr, nullptr, 0);
        if (converted == static_cast<int>(result.size())) return result;
    }
    return text;
}

std::string Field(const Json& object, const char* key, std::size_t max, bool required = false) {
    const auto result = object.value(key, std::string{});
    Require(result.size() <= max && result.find('\0') == std::string::npos &&
        (!required || !result.empty()), "MOD 清单字段缺失或过长。");
    return result;
}

std::optional<ModSupport> ParseSupport(const Json& document, const char* field) {
    const auto item = document.find(field);
    if (item == document.end()) return std::nullopt;
    Require(item->is_object(), "反馈和赞助字段必须为对象。");
    ModSupport support{Field(*item, "url", 2048), Field(*item, "description", 2048),
        Field(*item, "image", 800)};
    Require(!support.url.empty() || !support.description.empty() || !support.image.empty(),
        "反馈和赞助须包含链接、说明或图片。");
    if (!support.url.empty()) {
        Require(updater::IsHttpsUrl(support.url) && support.url.find('\\') == std::string::npos &&
            std::none_of(support.url.begin(), support.url.end(), [](unsigned char c) {
                return c <= 0x20 || c == 0x7f;
            }), "反馈和赞助链接必须是有效的 HTTPS 网址。");
    }
    if (!support.image.empty()) {
        SafeRelative(support.image);
        const auto extension = Fold(fs::path(updater::Wide(support.image)).extension().wstring());
        Require(support.image.starts_with("assets/") &&
            (extension == L".PNG" || extension == L".JPG" || extension == L".JPEG"),
            "反馈和赞助图片须为包内 assets/ 下的 PNG 或 JPEG 文件。");
    }
    return support;
}

bool DeclaresSupportImage(const Manifest& manifest, std::string_view path) {
    return !path.empty() && ((manifest.feedback && manifest.feedback->image == path) ||
        (manifest.sponsor && manifest.sponsor->image == path));
}

std::vector<std::string> StringFields(const Json& object, const char* key) {
    auto result = object.value(key, std::vector<std::string>{});
    Require(result.size() <= 128, "MOD 清单条目过多。");
    const std::set<std::string> unique(result.begin(), result.end());
    Require(unique.size() == result.size(), "MOD 清单条目重复。");
    return result;
}

void CheckPath(const fs::path& base, const fs::path& candidate) {
    const auto relative = candidate.lexically_normal().lexically_relative(base.lexically_normal());
    Require(!relative.empty() && !relative.is_absolute(), "MOD 路径超出游戏目录。");
    auto path = base;
    for (const auto& part : relative) {
        Require(part != L"..", "MOD 路径超出游戏目录。");
        path /= part;
        const auto attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const auto error = GetLastError();
            Require(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND,
                "无法检查 MOD 路径。");
        } else {
            Require((attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0, "MOD 路径包含重解析点。");
        }
    }
}

struct Handle {
    HANDLE value = INVALID_HANDLE_VALUE;
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

std::string Read(const fs::path& path, std::size_t max = kMaxDocument) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    Require(static_cast<bool>(input), "无法读取 MOD 文件。");
    const auto count = static_cast<std::streamoff>(input.tellg());
    Require(count >= 0 && static_cast<std::uint64_t>(count) <= max, "MOD 文件超过允许大小。");
    input.seekg(0);
    std::string result(static_cast<std::size_t>(count), '\0');
    if (!result.empty()) input.read(result.data(), static_cast<std::streamsize>(result.size()));
    Require(static_cast<bool>(input) && input.peek() == std::char_traits<char>::eof(), "读取 MOD 文件失败。");
    return result;
}

std::wstring GuidName() {
    GUID guid{};
    Require(SUCCEEDED(CoCreateGuid(&guid)), "无法分配 MOD 安装任务。");
    std::array<wchar_t, 40> result{};
    StringFromGUID2(guid, result.data(), static_cast<int>(result.size()));
    return result.data();
}

void AtomicWrite(const fs::path& path, std::string_view text) {
    const fs::path temporary(path.wstring() + L"." + GuidName() + L".tmp");
    {
        Handle file{CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL, nullptr)};
        DWORD written = 0;
        Require(file.value != INVALID_HANDLE_VALUE &&
            WriteFile(file.value, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) &&
            written == text.size() && FlushFileBuffers(file.value), "无法写入 MOD 设置。");
    }
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return;
        const auto error = GetLastError();
        if (error != ERROR_SHARING_VIOLATION && error != ERROR_ACCESS_DENIED) break;
        Sleep(25);
    }
    DeleteFileW(temporary.c_str());
    throw std::runtime_error("无法替换 MOD 设置。");
}

class StoreLock {
public:
    StoreLock(const fs::path& base, const fs::path& root) {
        const auto lock = root / L"store.lock";
        CheckPath(base, lock);
        fs::create_directories(root);
        for (int attempt = 0; attempt < 50; ++attempt) {
            handle_.value = CreateFileW(lock.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (handle_.value != INVALID_HANDLE_VALUE) {
                BY_HANDLE_FILE_INFORMATION info{};
                Require(GetFileInformationByHandle(handle_.value, &info) &&
                    !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT), "MOD 状态锁无效。");
                return;
            }
            if (GetLastError() != ERROR_SHARING_VIOLATION) break;
            Sleep(40);
        }
        throw std::runtime_error("MOD 状态正在写入或目录不可用。");
    }
private:
    Handle handle_;
};

struct State {
    Json entries = Json::object();
    std::vector<std::string> order;
    // Version directories archived or restored at the state commit boundary.
    std::vector<std::pair<fs::path, fs::path>> moves;
};

State LoadState(const fs::path& base, const fs::path& root) {
    const auto path = root / L"state.json";
    CheckPath(base, path);
    if (!fs::exists(path)) return {};
    const auto doc = Json::parse(Read(path));
    Require(doc.at("schema") == 1 && doc.at("entries").is_object() && doc.at("order").is_array(),
        "MOD 状态格式无效。");
    State state{doc.at("entries"), doc.at("order").get<std::vector<std::string>>()};
    Require(state.entries.size() <= 1024 && state.order.size() == state.entries.size(), "MOD 状态索引无效。");
    const std::set<std::string> seen(state.order.begin(), state.order.end());
    Require(seen.size() == state.order.size(), "MOD 状态索引重复。");
    for (const auto& id : state.order) {
        Require(ValidId(id) && state.entries.contains(id), "MOD 状态中的 ID 无效。");
        const auto& record = state.entries.at(id);
        Require(ValidVersion(record.at("version").get<std::string>()) && record.at("enabled").is_boolean(),
            "MOD 状态中的版本无效。");
        const auto previous = record.value("previous", std::string{});
        const auto key = record.value("key", std::string{});
        const auto source = record.value("source", std::string{});
        Require((previous.empty() || ValidVersion(previous)) && (key.empty() || ValidHex(key, 128)) &&
            (source.empty() || updater::IsHttpsUrl(source)), "MOD 状态记录无效。");
    }
    return state;
}

void SaveState(const fs::path& root, const State& state) {
    std::size_t moved = 0;
    try {
        for (const auto& [from, to] : state.moves) {
            Require(!fs::exists(to), "回滚备份目录已经存在，未覆盖任何文件。");
            fs::create_directories(to.parent_path());
            fs::rename(from, to);
            ++moved;
        }
        AtomicWrite(root / L"state.json", Json{{"schema", 1}, {"entries", state.entries}, {"order", state.order}}.dump(2));
    } catch (...) {
        while (moved) {
            const auto& [from, to] = state.moves[--moved];
            std::error_code ec;
            fs::rename(to, from, ec);
        }
        throw;
    }
    for (const auto& [from, to] : state.moves) {
        std::error_code ec;
        if (fs::is_empty(from.parent_path(), ec)) fs::remove(from.parent_path(), ec);
    }
}

const Json& Record(const State& state, std::string_view id) {
    Require(ValidId(id) && state.entries.contains(id), "找不到已安装的 MOD。");
    return state.entries.at(id);
}

Json& Record(State& state, std::string_view id) {
    Require(ValidId(id) && state.entries.contains(id), "找不到已安装的 MOD。");
    return state.entries.at(id);
}

fs::path VersionDirectory(const fs::path& root, std::string_view id, std::string_view version) {
    Require(ValidId(id) && ValidVersion(version), "MOD ID 或版本无效。");
    return root / fs::path(id) / L"versions" / fs::path(version);
}

fs::path SettingsPath(const fs::path& root, std::string_view id) {
    Require(ValidId(id), "MOD ID 无效。");
    return root / fs::path(id) / L"settings.json";
}

Json LoadSettings(const fs::path& base, const fs::path& root, std::string_view id) {
    const auto path = SettingsPath(root, id);
    CheckPath(base, path);
    if (!fs::exists(path)) return Json::object();
    auto settings = Json::parse(Read(path));
    Require(settings.is_object(), "MOD 设置必须为 JSON 对象。");
    return settings;
}

struct Algorithm {
    BCRYPT_ALG_HANDLE value = nullptr;
    ~Algorithm() { if (value) BCryptCloseAlgorithmProvider(value, 0); }
};

std::optional<std::array<UCHAR, 32>> HashBytes(std::string_view bytes) {
    Algorithm sha;
    std::array<UCHAR, 32> digest{};
    if (bytes.size() > (std::numeric_limits<ULONG>::max)() ||
        BCryptOpenAlgorithmProvider(&sha.value, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) {
        return std::nullopt;
    }
    // Null object storage is allocated by CNG and released with the hash;
    // this automatic allocation is supported starting with Windows 7.
    struct Hash {
        BCRYPT_HASH_HANDLE value = nullptr;
        ~Hash() { if (value) BCryptDestroyHash(value); }
    } hash;
    if (BCryptCreateHash(sha.value, &hash.value, nullptr, 0, nullptr, 0, 0) < 0 ||
        (!bytes.empty() && BCryptHashData(hash.value,
            reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())), static_cast<ULONG>(bytes.size()), 0) < 0) ||
        BCryptFinishHash(hash.value, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0) {
        return std::nullopt;
    }
    return digest;
}

bool VerifySignature(std::string_view key, std::string_view document, std::string_view signature) {
    if (!ValidHex(key, 128) || signature.size() != 64 || document.size() > kMaxDocument) return false;
    auto digest = HashBytes(document);
    Algorithm ecdsa;
    if (!digest ||
        BCryptOpenAlgorithmProvider(&ecdsa.value, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) < 0) return false;
    struct KeyBlob {
        BCRYPT_ECCKEY_BLOB header{BCRYPT_ECDSA_PUBLIC_P256_MAGIC, 32};
        std::array<UCHAR, 64> data{};
    } blob;
    static_assert(sizeof(KeyBlob) == sizeof(BCRYPT_ECCKEY_BLOB) + 64);
    for (std::size_t i = 0; i < blob.data.size(); ++i)
        blob.data[i] = static_cast<UCHAR>(HexValue(key[2 * i]) * 16 + HexValue(key[2 * i + 1]));
    struct Key {
        BCRYPT_KEY_HANDLE value = nullptr;
        ~Key() { if (value) BCryptDestroyKey(value); }
    } public_key;
    if (BCryptImportKeyPair(ecdsa.value, nullptr, BCRYPT_ECCPUBLIC_BLOB, &public_key.value,
        reinterpret_cast<PUCHAR>(&blob), sizeof(blob), 0) < 0) return false;
    return BCryptVerifySignature(public_key.value, nullptr, digest->data(), static_cast<ULONG>(digest->size()),
        reinterpret_cast<PUCHAR>(const_cast<char*>(signature.data())), static_cast<ULONG>(signature.size()), 0) >= 0;
}

struct Verified {
    Manifest manifest;
    std::string raw;
};

Verified ReadManifest(const fs::path& base, const fs::path& directory, bool verify_files) {
    const auto path = directory / L"mod.json";
    CheckPath(base, path);
    auto raw = Read(path);
    auto manifest = ParseManifest(raw);
    const auto signature = directory / L"mod.sig";
    CheckPath(base, signature);
    if (!manifest.public_key.empty()) {
        Require(fs::exists(signature) && VerifySignature(manifest.public_key, raw, Read(signature, 64)),
            "MOD 作者签名无效。");
    } else {
        Require(!fs::exists(signature), "找不到验证 MOD 签名的公钥。");
    }
    if (verify_files) {
        std::set<std::wstring> expected{L"MOD.JSON"};
        if (!manifest.public_key.empty()) expected.insert(L"MOD.SIG");
        for (const auto& file : manifest.files) {
            const auto relative = fs::path(updater::Wide(file.path));
            const auto target = directory / relative;
            CheckPath(base, target);
            updater::VerifyFile(target, file.size, file.sha256);
            expected.insert(Fold(relative.generic_wstring()));
        }
        for (const auto& entry : fs::recursive_directory_iterator(directory)) {
            CheckPath(base, entry.path());
            if (entry.is_directory()) continue;
            Require(entry.is_regular_file() &&
                expected.erase(Fold(entry.path().lexically_relative(directory).generic_wstring())) == 1,
                "MOD 压缩包包含未声明文件。");
        }
        Require(expected.empty(), "MOD 压缩包缺少声明文件。");
    }
    return {std::move(manifest), std::move(raw)};
}

}  // namespace

Manifest ParseManifest(std::string_view input) {
    Require(input.size() <= kMaxDocument, "MOD 清单超过允许大小。");
    const auto doc = Json::parse(input);
    Require(doc.is_object() && doc.at("schema") == 1, "MOD 清单格式不受支持。");
    Manifest manifest{};
    manifest.id = Field(doc, "id", 96, true);
    manifest.name = Field(doc, "name", 256, true);
    manifest.author = Field(doc, "author", 256, true);
    manifest.version = Field(doc, "version", 40, true);
    manifest.kind = Field(doc, "kind", 8, true);
    manifest.description = Field(doc, "description", 8192);
    manifest.homepage = Field(doc, "homepage", 2048);
    manifest.feature = Field(doc, "feature", 96);
    manifest.entry = Field(doc, "entry", 800);
    manifest.public_key = Field(doc, "public_key", 128);
    manifest.update_url = Field(doc, "update_url", 2048);
    manifest.feedback = ParseSupport(doc, "feedback");
    manifest.sponsor = ParseSupport(doc, "sponsor");
    manifest.default_enabled = doc.value("default_enabled", false);
    manifest.panel = doc.value("panel", Json::array());
    manifest.supports = StringFields(doc, "supports");
    manifest.conflicts = StringFields(doc, "conflicts");
    manifest.claims = StringFields(doc, "claims");
    manifest.replaces = StringFields(doc, "replaces");
    const auto minimum = Field(doc, "min_host_version", 40);
    if (!minimum.empty()) {
        Require(ValidVersion(minimum), "最低宿主版本格式无效。");
        if (updater::IsNewerVersion(minimum, PAL4_MOD_HOST_VERSION))
            throw std::runtime_error("请先更新 PAL4Mods 管理器至 " + minimum + " 或更新版本。");
    }
    Require(ValidId(manifest.id) && ValidVersion(manifest.version), "MOD ID 或版本无效。");
    if (const auto dependencies = doc.find("dependencies"); dependencies != doc.end()) {
        Require(dependencies->is_array() && dependencies->size() <= 128, "MOD 依赖列表无效。");
        std::set<std::string> ids;
        for (const auto& item : *dependencies) {
            Require(item.is_object(), "MOD 依赖声明无效。");
            Dependency dependency{Field(item, "id", 96, true), Field(item, "min_version", 40, true)};
            Require(ValidId(dependency.id) && dependency.id != manifest.id &&
                ValidVersion(dependency.min_version) && ids.insert(dependency.id).second,
                "MOD 依赖的 ID 或最低版本无效，或包含自引用、重复项。");
            if (item.contains("load_order")) {
                const auto order = Field(item, "load_order", 6, true);
                Require(order == "before" || order == "after", "MOD 依赖排序必须为 before 或 after。");
                dependency.order = order == "before" ? LoadOrder::before : LoadOrder::after;
            }
            manifest.dependencies.push_back(std::move(dependency));
        }
    }
    for (const auto& id : manifest.replaces) {
        Require(ValidId(id) && id != manifest.id && !manifest.public_key.empty() &&
                std::none_of(manifest.dependencies.begin(), manifest.dependencies.end(),
                    [&](const auto& dep) { return dep.id == id; }), "被合并的 MOD 声明无效。");
    }
    Require((manifest.homepage.empty() || updater::IsHttpsUrl(manifest.homepage)) &&
        (manifest.update_url.empty() || updater::IsHttpsUrl(manifest.update_url)),
        "MOD 网址必须使用 HTTPS。");
    Require(manifest.public_key.empty() || ValidHex(manifest.public_key, 128), "MOD 作者公钥无效。");
    std::string panel_error;
    if (!ValidatePanelSchema(manifest.panel, panel_error)) throw std::runtime_error(panel_error);
    Require(!manifest.supports.empty() && std::all_of(manifest.supports.begin(), manifest.supports.end(),
        [&](const auto& id) { return ValidId(id) || (id == "*" && manifest.kind == "content"); }),
        "MOD 支持版本标识无效。");
    Require(std::all_of(manifest.conflicts.begin(), manifest.conflicts.end(),
        [&](const auto& id) { return ValidId(id) && id != manifest.id; }), "MOD 冲突 ID 无效。");
    Require((manifest.claims.empty() || manifest.kind == "native") &&
        std::all_of(manifest.claims.begin(), manifest.claims.end(), ValidId), "MOD 独占能力 ID 无效。");
    if (manifest.kind == "official") {
        Require(std::find(kFeatures.begin(), kFeatures.end(), manifest.feature) != kFeatures.end() &&
            manifest.id == std::string(kOfficialPrefix) + manifest.feature,
            "未知官方功能 ID。");
        Require(manifest.entry == "bin/" + manifest.feature + ".dll" &&
            !manifest.public_key.empty(), "官方功能 DLL 须使用其功能名并提供作者公钥。");
    } else if (manifest.kind == "native") {
        SafeRelative(manifest.entry);
        const auto extension = fs::path(updater::Wide(manifest.entry)).extension().wstring();
        Require((manifest.feature.empty() || manifest.feature == "widescreen") && !manifest.id.starts_with(kOfficialPrefix) &&
            manifest.entry.starts_with("bin/") && Fold(extension) == L".DLL" && !manifest.public_key.empty(),
            "原生 MOD 必须声明作者公钥和 bin/ 中的 DLL。");
    } else {
        Require(manifest.kind == "content" && manifest.feature.empty() && manifest.entry.empty() &&
            !manifest.id.starts_with(kOfficialPrefix), "MOD 类型或 ID 无效。");
    }
    if (doc.contains("required_hooks")) {
        Require(manifest.kind != "content", "内容 MOD 无需声明宿主钩子。");
        auto& required = manifest.required_hooks.emplace();
        for (const auto& name : StringFields(doc, "required_hooks")) {
            pal4::inject::HookId hook;
            Require(pal4::inject::TryParseHookId(name, &hook) && pal4::inject::IsBootstrapHook(hook),
                    "MOD 声明了当前宿主不支持的启动钩子。");
            required.push_back(hook);
        }
    }
    if (doc.contains("patch_ranges")) {
        const auto& ranges = doc.at("patch_ranges");
        Require(manifest.kind != "content" && ranges.is_array() && ranges.size() <= kMaxPatchRanges,
            "MOD 代码修改范围清单无效。");
        for (const auto& item : ranges) {
            const auto build = Field(item, "build", 96, true);
            Require(std::find(manifest.supports.begin(), manifest.supports.end(), build) != manifest.supports.end(),
                "MOD 代码修改范围声明了未支持的游戏版本。");
            const auto& rva_field = item.at("rva");
            const auto& size_field = item.at("size");
            Require(rva_field.is_number_unsigned() && size_field.is_number_unsigned(),
                "MOD 代码修改偏移和长度须为非负整数。");
            const auto rva = rva_field.get<std::uint64_t>();
            const auto size = size_field.get<std::uint64_t>();
            Require(rva >= 0x1000 && rva < kX86AddressSpace && size > 0 && size <= kX86AddressSpace - rva,
                "MOD 代码修改范围超出 x86 映像地址空间。");
            manifest.patch_ranges.push_back({build, static_cast<std::uint32_t>(rva), static_cast<std::uint32_t>(size)});
        }
    }
    const auto& files = doc.at("files");
    Require(files.is_array() && files.size() <= kMaxEntries - 2, "MOD 文件清单无效。");
    constexpr std::string_view cs_directory = "gamedata/editData/script/";
    std::set<std::wstring> seen;
    std::uint64_t size = 0;
    bool entry_found = manifest.entry.empty();
    for (const auto& item : files) {
        Require(item.is_object() && item.at("size").is_number_unsigned(), "MOD 文件大小无效。");
        File file{Field(item, "path", 800, true), item.at("size").get<std::uint64_t>(),
            Field(item, "sha256", 64, true)};
        SafeRelative(file.path);
        const auto ext = Fold(fs::path(updater::Wide(file.path)).extension().wstring());
        const bool openvr_file = manifest.kind == "official" && manifest.feature == "steamvr" &&
            (file.path == "bin/openvr_api.dll" || file.path == "bin/OPENVR_LICENSE.txt" ||
             file.path == "bin/vr_probe.exe");
        const bool cs_file = manifest.kind == "official" && manifest.feature == "cs_scripts" &&
            file.path.starts_with(cs_directory) && file.path.size() > cs_directory.size() + 3 &&
            file.path.find('/', cs_directory.size()) == std::string::npos && ext == L".CS";
        const bool resources = manifest.kind != "official" && file.path.starts_with("gamedata/");
        const bool official_entry = manifest.kind == "official" && file.path == manifest.entry;
        const bool support_image = DeclaresSupportImage(manifest, file.path);
        Require(resources || official_entry || openvr_file || cs_file || support_image ||
            (manifest.kind == "native" && file.path.starts_with("bin/")),
            "MOD 文件须位于 gamedata/、原生 MOD 的 bin/，或为声明的 assets/ 图片。");
        Require(!support_image || (file.size > 0 && file.size <= kMaxSupportImage),
            "反馈和赞助图片须在 2 MiB 以内。");
        if (file.path.starts_with("gamedata/")) {
            Require(ext != L".DLL" && ext != L".EXE" && ext != L".BAT" && ext != L".CMD" &&
                ext != L".COM" && ext != L".PS1" && ext != L".MSI", "资源路径不能包含程序文件。");
        }
        Require(seen.insert(Fold(updater::Wide(file.path))).second, "MOD 包包含重复路径。");
        Require(ValidHex(file.sha256, 64) && file.size <= kMaxExpanded - size, "MOD 文件校验信息无效。");
        size += file.size;
        entry_found = entry_found || file.path == manifest.entry;
        manifest.files.push_back(std::move(file));
    }
    Require(entry_found, "MOD 清单未声明入口 DLL。");
    for (const auto* support : {&manifest.feedback, &manifest.sponsor}) {
        if (*support && !(*support)->image.empty()) {
            Require(std::any_of(manifest.files.begin(), manifest.files.end(), [&](const File& file) {
                return file.path == (*support)->image;
            }), "反馈或赞助图片未列入 MOD 文件清单。");
        }
    }
    return manifest;
}

bool IsCompatible(const Manifest& manifest, std::string_view build_id) noexcept {
    if (build_id.empty()) return false;
    return std::any_of(manifest.supports.begin(), manifest.supports.end(), [&](const auto& support) {
        return support == build_id || (support == "*" && manifest.kind == "content");
    });
}

bool HasConflict(const Manifest& first, const Manifest& second) noexcept {
    return first.id != second.id &&
        ((first.feature == "widescreen" && second.feature == "widescreen") ||
         std::find(first.conflicts.begin(), first.conflicts.end(), second.id) != first.conflicts.end() ||
         std::find(second.conflicts.begin(), second.conflicts.end(), first.id) != second.conflicts.end() ||
         std::any_of(first.claims.begin(), first.claims.end(), [&](const auto& claim) {
             return std::find(second.claims.begin(), second.claims.end(), claim) != second.claims.end();
         }) ||
         std::any_of(first.patch_ranges.begin(), first.patch_ranges.end(), [&](const auto& a) {
             const auto end_a = static_cast<std::uint64_t>(a.rva) + a.size;
             return std::any_of(second.patch_ranges.begin(), second.patch_ranges.end(), [&](const auto& b) {
                 const auto end_b = static_cast<std::uint64_t>(b.rva) + b.size;
                 return a.build == b.build && a.rva < end_b && b.rva < end_a;
             });
         }));
}

bool ListedConflict(std::string_view first, std::string_view second,
                    const std::vector<ConflictGroup>& registered) noexcept {
    if (first == second) return false;
    for (const auto& group : registered) {
        bool has_first = false;
        bool has_second = false;
        for (const auto& mod : group.mods) {
            const std::string_view candidate(mod);
            has_first = has_first || candidate == first;
            has_second = has_second || candidate == second;
        }
        if (has_first && has_second) return true;
    }
    return false;
}

bool HasConflict(const Manifest& first, const Manifest& second,
                 const std::vector<ConflictGroup>& registered) noexcept {
    return HasConflict(first, second) || ListedConflict(first.id, second.id, registered);
}

namespace {

std::optional<std::string_view> ListedConflictReason(std::string_view first, std::string_view second,
    const std::vector<ConflictGroup>& registered) noexcept {
    if (first == second) return std::nullopt;
    for (const auto& group : registered) {
        bool has_first = false;
        bool has_second = false;
        for (const auto& mod : group.mods) {
            const std::string_view candidate(mod);
            has_first = has_first || candidate == first;
            has_second = has_second || candidate == second;
        }
        if (has_first && has_second) return std::string_view(group.reason);
    }
    return std::nullopt;
}

std::optional<std::string> ConflictMessage(const Manifest& candidate, const Manifest& other,
    const std::vector<ConflictGroup>& registered) {
    if (candidate.id == other.id) return std::nullopt;
    const auto reason = ListedConflictReason(candidate.id, other.id, registered);
    if (!HasConflict(candidate, other) && !reason) return std::nullopt;
    std::string message = "MOD 与 " + other.name + " 冲突";
    if (reason && !reason->empty()) {
        message += "：";
        message += *reason;
        const auto last = message.back();
        if (last != '。' && last != '！' && last != '!') message += "。";
    } else {
        message += "。";
    }
    return message;
}

std::string ConflictDetail(const Manifest& candidate, const Manifest& other,
    const std::vector<ConflictGroup>& registered) {
    if (const auto reason = ListedConflictReason(candidate.id, other.id, registered);
        reason && !reason->empty()) {
        std::string text(*reason);
        const auto last = text.back();
        if (last != '。' && last != '！' && last != '!') text += "。";
        return text;
    }
    if (candidate.feature == "widescreen" && other.feature == "widescreen")
        return "同一时间只启用一个宽屏实现。";
    return "清单声明的冲突（conflicts、claims 或 patch_ranges）。";
}

std::vector<ConflictGroup> ParseConflicts(const std::string& text, std::vector<std::string>* warnings) {
    Require(text.size() <= kMaxDocument, "冲突登记超过允许大小。");
    const auto doc = Json::parse(text);
    Require(doc.is_object() && doc.contains("schema") && doc.at("schema") == 1 &&
        doc.contains("entries") && doc.at("entries").is_array() &&
        doc.at("entries").size() <= kMaxConflictGroups, "冲突登记格式无效。");
    std::vector<ConflictGroup> result;
    std::set<std::string> ids;
    const auto skip = [&](const char* detail) {
        if (warnings) warnings->push_back(std::string("已跳过无效的冲突登记项：") + detail);
    };
    for (const auto& item : doc.at("entries")) {
        try {
            Require(item.is_object(), "登记项必须为对象。");
            const auto id = item.value("id", std::string{});
            const auto reason = item.value("reason", std::string{});
            Require(id.size() <= 96 && id.find('\0') == std::string::npos &&
                reason.size() <= 1024 && reason.find('\0') == std::string::npos, "登记项字段过长。");
            Require(id.empty() || ValidId(id), "登记项 ID 无效。");
            Require(id.empty() || !ids.contains(id), "登记项 ID 重复。");
            const auto mods = item.find("mods");
            Require(mods != item.end() && mods->is_array() && mods->size() >= 2 && mods->size() <= 64,
                "MOD 列表必须包含 2 到 64 个 ID。");
            ConflictGroup group{id, {}, reason};
            for (const auto& value : *mods) {
                Require(value.is_string(), "MOD ID 必须为字符串。");
                const auto& mod = value.get_ref<const std::string&>();
                Require(ValidId(mod), "MOD ID 无效。");
                Require(std::find(group.mods.begin(), group.mods.end(), mod) == group.mods.end(),
                    "MOD ID 重复。");
                group.mods.push_back(mod);
            }
            if (!id.empty()) ids.insert(id);
            result.push_back(std::move(group));
        } catch (const std::exception& error) {
            skip(error.what());
        }
    }
    return result;
}

// Conflict checks run offline in the launcher and inside the game host, so they
// only read the cache written by ReadConflicts.
std::vector<ConflictGroup> CachedConflicts(const fs::path& base, const fs::path& root) {
    try {
        const auto path = root / L"conflicts.json";
        CheckPath(base, path);
        if (!fs::exists(path)) return {};
        const auto cached = Json::parse(Read(path, kMaxDocument * 2 + 4096));
        Require(cached.is_object() && cached.contains("url") &&
            cached.at("url").is_string() && cached.at("url").get_ref<const std::string&>() == kOfficialConflictsUrl &&
            cached.contains("conflicts") && cached.at("conflicts").is_string(), "冲突登记缓存无效。");
        return ParseConflicts(cached.at("conflicts").get_ref<const std::string&>(), nullptr);
    } catch (const std::exception&) {
        return {};
    }
}

}  // namespace

namespace {
std::string MustBeAbove(const Manifest& first, const Manifest& second) {
    return first.name + " 必须排在 " + second.name + " 上方。";
}
}

std::string PriorityOrderError(const Manifest& first, const Manifest& second) {
    const auto requires_order = [](const Manifest& mod, const Manifest& dependency, LoadOrder order) {
        return std::any_of(mod.dependencies.begin(), mod.dependencies.end(), [&](const auto& item) {
            return item.id == dependency.id && item.order == order;
        });
    };
    if (requires_order(first, second, LoadOrder::after) ||
        requires_order(second, first, LoadOrder::before)) return MustBeAbove(second, first);
    return {};
}

namespace {

constexpr char kZipScript[] = R"PS(param([string]$Package,[string]$Destination,[string]$Kind,[string]$SpaceReport,[long]$ExpandedLimit)
$ErrorActionPreference = 'Stop'
if ($PSVersionTable.PSVersion.Major -lt 5) { exit 27 }
try {
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    if (!([IO.Compression.ZipArchiveEntry]).GetProperty('ExternalAttributes')) { exit 27 }
} catch { exit 27 }
$archive = [IO.Compression.ZipFile]::OpenRead($Package)
try {
    if ($archive.Entries.Count -gt 10000) { throw 'Too many entries' }
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $total = [long]0
    $root = [IO.Path]::GetFullPath($Destination) + [IO.Path]::DirectorySeparatorChar
    foreach ($entry in $archive.Entries) {
        $raw = $entry.FullName
        $isDir = $raw.EndsWith('/')
        $name = if ($isDir) { $raw.Substring(0,$raw.Length - 1) } else { $raw }
        if (!$name -or $name.Length -gt 800 -or $name -match '[\\:\x00-\x1f\x7f<>|?*"]' -or !$seen.Add($name)) {
            throw 'Invalid or duplicate ZIP path'
        }
        foreach ($component in $name.Split('/')) {
            if (!$component -or $component.EndsWith('.') -or $component.EndsWith(' ') -or
                $component -match '^(CON|PRN|AUX|NUL|COM[1-9\u00b9\u00b2\u00b3]|LPT[1-9\u00b9\u00b2\u00b3]) *(\.|$)') {
                throw 'Invalid ZIP component'
            }
        }
        $attributes = $entry.ExternalAttributes
        $unixType = ($attributes -shr 16) -band 0xf000
        if (($attributes -band 0x400) -or ($unixType -ne 0 -and $unixType -ne 0x8000 -and
            !($isDir -and $unixType -eq 0x4000))) { throw 'Non-regular ZIP entry' }
        if ($Kind -eq 'bundle') {
            if ($isDir -or $name.Contains('/') -or
                ($name -notmatch '\.zip$' -and $name -ne 'bundle.json')) { throw 'Unexpected bundle entry' }
        } elseif ($name -cne 'mod.json' -and $name -cne 'mod.sig' -and
            $name -cne 'gamedata' -and $name -cne 'bin' -and $name -cne 'assets' -and
            !$name.StartsWith('gamedata/',[StringComparison]::Ordinal) -and
            !$name.StartsWith('bin/',[StringComparison]::Ordinal) -and
            !$name.StartsWith('assets/',[StringComparison]::Ordinal)) { throw 'Unexpected package entry' }
        $limit = if ($name -ceq 'mod.json' -or $name -ceq 'bundle.json') { 2097152 }
            elseif ($name -ceq 'mod.sig') { 64 } else { $ExpandedLimit }
        if ($entry.Length -lt 0 -or $entry.Length -gt $limit -or
            $total -gt ($ExpandedLimit - $entry.Length)) { throw 'Expanded ZIP limit' }
        $total += $entry.Length
        if ($isDir -and $entry.Length -ne 0) { throw 'Invalid ZIP directory' }
    }
    # The staging directory exists, but the payload directory does not. Query
    # the actual volume and the space available to this caller, including quotas.
    Add-Type -TypeDefinition @'
using System.Runtime.InteropServices;
public static class Pal4StageSpace {
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    public static extern bool GetDiskFreeSpaceEx(string directory, out ulong available,
                                                out ulong capacity, out ulong free);
}
'@
    [UInt64]$available = 0
    [UInt64]$capacity = 0
    [UInt64]$free = 0
    if (![Pal4StageSpace]::GetDiskFreeSpaceEx([IO.Path]::GetDirectoryName($Destination),
            [ref]$available, [ref]$capacity, [ref]$free)) { exit 29 }
    $required = $total
    # Always report the expanded size first: the host scales the extraction
    # timeout with it instead of using a fixed deadline.
    $spaceTmp = "$SpaceReport.tmp"
    [IO.File]::WriteAllText($spaceTmp, "$required $available`n")
    Move-Item -LiteralPath $spaceTmp -Destination $SpaceReport -Force
    if ($available -lt $required) {
        exit 28
    }
    $buffer = New-Object byte[] 65536
    foreach ($entry in $archive.Entries) {
        if ($entry.FullName.EndsWith('/')) { continue }
        $target = [IO.Path]::GetFullPath((Join-Path $Destination $entry.FullName))
        if (!$target.StartsWith($root,[StringComparison]::OrdinalIgnoreCase)) { throw 'Path escapes stage' }
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target)) | Out-Null
        $inputStream = $entry.Open()
        try {
            $outputStream = [IO.File]::Open($target,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write)
            try {
                $remaining = $entry.Length
                while ($remaining -gt 0) {
                    $read = $inputStream.Read($buffer,0,[int][Math]::Min([long]$buffer.Length,$remaining))
                    if ($read -le 0) { throw 'Truncated ZIP entry' }
                    $outputStream.Write($buffer,0,$read)
                    $remaining -= $read
                }
                if ($inputStream.ReadByte() -ne -1) { throw 'Expanded ZIP size mismatch' }
            } finally { $outputStream.Dispose() }
        } finally { $inputStream.Dispose() }
    }
} finally { $archive.Dispose() }
)PS";

class Stage {
public:
    explicit Stage(const fs::path& base, const fs::path& root)
        : base_(base), directory(root / L".stage" / GuidName()) {
        CheckPath(base_, directory);
        Require(fs::create_directories(directory), "无法创建 MOD 暂存目录。");
    }

    ~Stage() {
        if (preserve_) return;
        try {
            const auto relative = directory.lexically_relative(base_);
            if (relative.empty() || directory.parent_path().filename() != L".stage") return;
            CheckPath(base_, directory);
            for (const auto& entry : fs::recursive_directory_iterator(directory))
                CheckPath(base_, entry.path());
            fs::remove_all(directory);
        } catch (...) {
            // A failed cleanup keeps only a unique staging directory.
        }
    }

    void Preserve() noexcept { preserve_ = true; }

    fs::path Unpack(const fs::path& zip, std::wstring_view kind, std::wstring_view name = L"payload") const {
        Require(fs::is_regular_file(zip) && fs::file_size(zip) <= kMaxPackage, "MOD 包不存在或超过大小限制。");
        const auto output = directory / fs::path(name);
        CheckPath(base_, output);
        Require(fs::create_directory(output), "无法创建 MOD 解压目录。");
        const auto script = directory / L"unpack.ps1";
        if (!fs::exists(script)) AtomicWrite(script, kZipScript);
        std::array<wchar_t, MAX_PATH> system{};
        const auto count = GetSystemDirectoryW(system.data(), static_cast<UINT>(system.size()));
        Require(count && count < system.size(), "无法确定系统 PowerShell 路径。");
        const auto powershell = fs::path(system.data()) / L"WindowsPowerShell/v1.0/powershell.exe";
        const auto space_report = directory / L"space.txt";
        std::error_code ignored;
        fs::remove(space_report, ignored);
        std::wstring args = updater::QuoteArgument(powershell.wstring()) +
            L" -NoProfile -NonInteractive -ExecutionPolicy Bypass -File " + updater::QuoteArgument(script.wstring()) +
            L" -Package " + updater::QuoteArgument(fs::absolute(zip).wstring()) +
            L" -Destination " + updater::QuoteArgument(output.wstring()) + L" -Kind " + updater::QuoteArgument(kind) +
            L" -SpaceReport " + updater::QuoteArgument(space_report.wstring()) +
            L" -ExpandedLimit " + std::to_wstring(kMaxExpanded);
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        Require(CreateProcessW(powershell.c_str(), args.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
            directory.c_str(), &startup, &process), "无法启动 MOD 解压程序。");
        const Handle child{process.hProcess}, thread{process.hThread};
        // The script reports the expanded size before extracting. Scale the
        // deadline with it (10 minutes plus about 2 MiB/s) so a large video
        // package is not cut off on a slow disk.
        constexpr std::uint64_t kBaseTimeout = 10 * 60 * 1000;
        constexpr std::uint64_t kExtractBytesPerSecond = 2 * 1024 * 1024;
        const auto started = GetTickCount64();
        std::uint64_t timeout = kBaseTimeout;
        bool reported = false;
        for (;;) {
            const auto wait = WaitForSingleObject(child.value, 500);
            if (wait == WAIT_OBJECT_0) break;
            if (wait == WAIT_FAILED) {
                TerminateProcess(child.value, 1);
                WaitForSingleObject(child.value, 5000);
                throw std::runtime_error("无法等待 MOD 解压程序。");
            }
            if (!reported) {
                std::uint64_t required = 0, available = 0;
                char newline = '\0';
                if (std::ifstream report{space_report, std::ios::binary};
                    (report >> required >> available) && report.get(newline) && newline == '\n') {
                    reported = true;
                    timeout = kBaseTimeout + required * 1000 / kExtractBytesPerSecond;
                }
            }
            if (GetTickCount64() - started > timeout) {
                TerminateProcess(child.value, 1);
                WaitForSingleObject(child.value, 5000);
                throw std::runtime_error("MOD 解压超时。");
            }
        }
        DWORD exit = 1;
        Require(GetExitCodeProcess(child.value, &exit), "无法读取 MOD 解压结果。");
        Require(exit != updater::kZipRuntimeUnavailable, updater::kZipRuntimeMessage);
        if (exit == 28) {
            std::uint64_t required = 0, available = 0;
            if (std::ifstream report{space_report}; report >> required >> available) {
                updater::RequireAvailableSpace(required, available);
            }
            throw std::runtime_error("MOD 解压暂存盘空间不足。请释放空间后重试。");
        }
        Require(exit != 29, "无法查询 MOD 解压暂存盘的可用空间。");
        Require(exit == 0, "MOD 包解压失败或内容无效。");
        return output;
    }

private:
    const fs::path& base_;
    bool preserve_ = false;
public:
    const fs::path directory;
};

}  // namespace

namespace {

Installed ReadInstalled(const fs::path& base, const fs::path& root, const State& state,
    const std::string& id, bool verify_files) {
    const auto& record = Record(state, id);
    Installed result{};
    result.enabled = record.at("enabled").get<bool>();
    result.previous_version = record.value("previous", std::string{});
    result.update_source = CurrentOfficialFeed(record.value("source", std::string{}), id);
    const auto version = record.at("version").get<std::string>();
    result.directory = VersionDirectory(root, id, version);
    for (const auto& [from, to] : state.moves)
        if (to == result.directory.parent_path()) result.directory = from / fs::path(version);
    try {
        result.manifest = ReadManifest(base, result.directory, verify_files).manifest;
        Require(result.manifest.id == id && result.manifest.version == version &&
            result.manifest.public_key == record.value("key", std::string{}), "MOD 清单与已确认版本或公钥不匹配。");
        result.settings = LoadSettings(base, root, id);
    } catch (const std::exception& ex) {
        result.manifest = {};
        result.manifest.id = result.manifest.name = id;
        result.manifest.version = version;
        result.error = ex.what();
    }
    return result;
}

using Manifests = std::map<std::string, Manifest, std::less<>>;

Manifests EnabledManifests(const State& state, const Manifests& manifests) {
    Manifests result;
    for (const auto& [id, manifest] : manifests)
        if (Record(state, id).at("enabled").get<bool>()) result.emplace(id, manifest);
    return result;
}

Manifests ReadManifests(const fs::path& base, const fs::path& root, const State& state,
                        const std::vector<const Manifest*>& replacements = {}) {
    Manifests manifests;
    for (const auto* replacement : replacements) manifests.emplace(replacement->id, *replacement);
    for (const auto& id : state.order) {
        if (!SupportsModId(id) || manifests.contains(id)) continue;
        auto installed = ReadInstalled(base, root, state, id, false);
        if (installed.error.empty()) manifests.emplace(id, std::move(installed.manifest));
    }
    return manifests;
}

struct DependencyOrder {
    std::vector<std::string> sorted;
    std::vector<std::string> blocked;
};

DependencyOrder SortDependencies(const std::vector<std::string>& preferred, const Manifests& manifests,
                                 bool registration_order) {
    const auto count = preferred.size();
    std::map<std::string_view, std::size_t, std::less<>> index;
    for (std::size_t i = 0; i < count; ++i) index.emplace(preferred[i], i);
    std::vector<std::vector<std::size_t>> successors(count);
    std::vector<std::size_t> incoming(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto mod = manifests.find(preferred[i]);
        if (mod == manifests.end()) continue;
        for (const auto& dependency : mod->second.dependencies) {
            const auto target = index.find(dependency.id);
            if (target == index.end() || !manifests.contains(dependency.id)) continue;
            if (!registration_order && dependency.order == LoadOrder::unspecified) continue;
            const bool before = !registration_order && dependency.order == LoadOrder::before;
            const auto source = before ? i : target->second;
            const auto destination = before ? target->second : i;
            successors[source].push_back(destination);
            ++incoming[destination];
        }
    }
    std::set<std::size_t> ready;
    for (std::size_t i = 0; i < count; ++i) {
        if (incoming[i] == 0) ready.insert(i);
    }
    DependencyOrder result;
    while (!ready.empty()) {
        const auto i = *ready.begin();
        ready.erase(ready.begin());
        result.sorted.push_back(preferred[i]);
        for (const auto next : successors[i]) {
            if (--incoming[next] == 0) ready.insert(next);
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (incoming[i] != 0) result.blocked.push_back(preferred[i]);
    }
    return result;
}

void ArrangePriority(State& state, const Manifests& manifests) {
    const auto enabled = EnabledManifests(state, manifests);
    const auto registration = SortDependencies(state.order, enabled, true);
    if (!registration.blocked.empty()) {
        throw std::runtime_error("MOD 依赖存在循环：" + registration.blocked.front());
    }
    auto priority = SortDependencies(state.order, enabled, false);
    if (!priority.blocked.empty()) {
        throw std::runtime_error("MOD 优先级约束存在循环：" + priority.blocked.front());
    }
    state.order = std::move(priority.sorted);
}

std::string DependencyIssue(const State& state, const Manifests& manifests, const Manifest& manifest) {
    std::vector<const Manifest*> inspect{&manifest};
    std::set<std::string_view> seen{manifest.id};
    for (std::size_t i = 0; i < inspect.size(); ++i) {
        const auto& mod = *inspect[i];
        for (const auto& dependency : mod.dependencies) {
            const auto found = manifests.find(dependency.id);
            const auto label = found == manifests.end() ? dependency.id : found->second.name;
            const auto requirement = mod.name + " 需要 " + label + "（最低 " + dependency.min_version + "）：";
            if (found == manifests.end()) return requirement + "未安装或包无效。";
            if (updater::IsNewerVersion(dependency.min_version, found->second.version)) {
                return requirement + "当前版本为 " + found->second.version + "。";
            }
            if (!Record(state, dependency.id).at("enabled").get<bool>()) {
                return requirement + "请先启用依赖。";
            }
            if (seen.insert(dependency.id).second) inspect.push_back(&found->second);
        }
    }
    return {};
}

void CheckEnabledDependencies(const State& state, const Manifests& manifests, const Manifest& mod) {
    if (!Record(state, mod.id).at("enabled").get<bool>()) return;
    const auto issue = DependencyIssue(state, manifests, mod);
    if (!issue.empty()) throw std::runtime_error(issue);
}

void CheckAffectedDependents(const State& state, const Manifests& manifests,
                             const std::set<std::string, std::less<>>& changed) {
    auto affected = changed;
    bool expanded = true;
    while (expanded) {
        expanded = false;
        for (const auto& [id, mod] : manifests) {
            if (!Record(state, id).at("enabled").get<bool>() || affected.contains(id)) continue;
            if (std::any_of(mod.dependencies.begin(), mod.dependencies.end(), [&](const auto& dependency) {
                return affected.contains(dependency.id);
            })) { affected.insert(id); expanded = true; }
        }
    }
    for (const auto& id : affected) {
        const auto found = manifests.find(id);
        if (found != manifests.end()) CheckEnabledDependencies(state, manifests, found->second);
    }
}

void CheckDependents(const State& state, const Manifests& manifests, std::string_view id,
                     std::string_view replacement_version = {}) {
    for (const auto& [owner, mod] : manifests) {
        if (!Record(state, owner).at("enabled").get<bool>()) continue;
        for (const auto& dependency : mod.dependencies) {
            if (dependency.id != id) continue;
            if (replacement_version.empty() || updater::IsNewerVersion(dependency.min_version, replacement_version)) {
                throw std::runtime_error("请先停用 " + mod.name + "：它需要 " + std::string(id) +
                    "（最低 " + dependency.min_version + "）。");
            }
        }
    }
}

void CheckConflicts(const fs::path& base, const fs::path& root, const State& state, const Manifest& candidate,
                    const std::vector<ConflictGroup>& registered) {
    for (const auto& id : state.order) {
        if (id == candidate.id || !Record(state, id).at("enabled").get<bool>()) continue;
        const auto other = ReadInstalled(base, root, state, id, false);
        if (other.error.empty()) {
            if (auto message = ConflictMessage(candidate, other.manifest, registered))
                throw std::runtime_error(*message);
        }
    }
}

EnablePlan PlanEnableImpl(const fs::path& base, const fs::path& root, const State& state, std::string_view id,
                          bool verify_files) {
    const auto current = ReadInstalled(base, root, state, std::string(id), verify_files);
    if (!current.error.empty()) throw std::runtime_error(current.error);
    const auto manifests = ReadManifests(base, root, state);
    const auto registered = CachedConflicts(base, root);
    EnablePlan plan;

    std::set<std::string, std::less<>> enabling;
    std::set<std::string, std::less<>> missing_ids;
    std::vector<const Manifest*> required{&current.manifest};
    enabling.insert(std::string(id));
    for (std::size_t i = 0; i < required.size(); ++i) {
        const auto& mod = *required[i];
        for (const auto& dependency : mod.dependencies) {
            const auto found = manifests.find(dependency.id);
            const auto label = found == manifests.end() ? dependency.id : found->second.name;
            const auto requirement = mod.name + " 需要 " + label + "（最低 " + dependency.min_version + "）：";
            if (found == manifests.end()) {
                if (missing_ids.insert(dependency.id).second)
                    plan.missing.push_back({dependency.id, label, requirement + "未安装或包无效。"});
                continue;
            }
            if (updater::IsNewerVersion(dependency.min_version, found->second.version)) {
                if (missing_ids.insert(dependency.id).second)
                    plan.missing.push_back({dependency.id, label,
                        requirement + "当前版本为 " + found->second.version + "。"});
                continue;
            }
            if (enabling.insert(dependency.id).second) required.push_back(&found->second);
        }
    }
    if (!plan.missing.empty()) return plan;

    for (const auto* mod : required) {
        if (mod->id == id || Record(state, mod->id).at("enabled").get<bool>()) continue;
        plan.enable.push_back(mod->id);
    }
    for (std::size_t i = 0; i < required.size(); ++i) {
        for (std::size_t j = i + 1; j < required.size(); ++j) {
            if (auto message = ConflictMessage(*required[i], *required[j], registered))
                throw std::runtime_error("无法同时启用：" + *message);
        }
    }

    std::set<std::string, std::less<>> disabling;
    std::map<std::string, std::string, std::less<>> details;
    for (const auto& other_id : state.order) {
        if (enabling.contains(other_id) || !Record(state, other_id).at("enabled").get<bool>()) continue;
        const auto other = manifests.find(other_id);
        if (other == manifests.end()) continue;
        for (const auto* mod : required) {
            if (ConflictMessage(*mod, other->second, registered)) {
                disabling.insert(other_id);
                details.try_emplace(other_id, ConflictDetail(*mod, other->second, registered));
                break;
            }
        }
    }
    bool expanded = true;
    while (expanded) {
        expanded = false;
        for (const auto& [mod_id, manifest] : manifests) {
            if (disabling.contains(mod_id) || enabling.contains(mod_id)) continue;
            if (!Record(state, mod_id).at("enabled").get<bool>()) continue;
            const bool depends = std::any_of(manifest.dependencies.begin(), manifest.dependencies.end(),
                [&](const auto& dependency) { return disabling.contains(dependency.id); });
            if (depends) {
                disabling.insert(mod_id);
                details.try_emplace(mod_id, "它依赖的 MOD 将被停用，需要一并停用。");
                expanded = true;
            }
        }
    }
    for (const auto& other_id : state.order) {
        if (!disabling.contains(other_id)) continue;
        const auto found = manifests.find(other_id);
        const auto detail = details.find(other_id);
        plan.disable.push_back({other_id, found == manifests.end() ? other_id : found->second.name,
            detail == details.end() ? std::string("与启用的 MOD 冲突。") : detail->second});
    }
    return plan;
}

std::optional<fs::path> PreparePromotion(const fs::path& base, const fs::path& root,
    const Verified& verified, State& state, bool trust_new_key, bool require_newer) {
    const auto& manifest = verified.manifest;
    const auto existing = state.entries.find(manifest.id);
    const bool installed = existing != state.entries.end();
    const auto old_key = installed ? existing->value("key", std::string{}) : std::string{};
    const auto old_version = installed ? existing->at("version").get<std::string>() : std::string{};
    Require(!(installed && !old_key.empty() && manifest.public_key.empty()), "已绑定作者公钥的 MOD 必须继续签名。");
    Require(manifest.public_key.empty() || old_key == manifest.public_key || trust_new_key,
        "请确认 MOD 作者公钥。");
    if (require_newer && installed)
        Require(updater::IsNewerVersion(manifest.version, old_version), "作者更新版本必须高于已安装版本。");
    if (!require_newer && installed && manifest.version != old_version)
        Require(updater::IsNewerVersion(manifest.version, old_version), "请使用 MOD 回滚来恢复较早版本。");
    if (installed && old_version == manifest.version)
        Require(old_key == manifest.public_key, "更换公钥需要新的 MOD 版本号。");

    const auto destination = VersionDirectory(root, manifest.id, manifest.version);
    CheckPath(base, destination);
    const bool already_present = fs::exists(destination);
    if (already_present) {
        const auto disk = ReadManifest(base, destination, true);
        Require(disk.raw == verified.raw, "该 MOD 版本已存在且文件清单不同。");
    }

    if (!installed) {
        bool enable_by_default = manifest.kind == "official" && manifest.default_enabled;
        if (enable_by_default && manifest.feature == "widescreen") {
            // Adding another provider must not replace a player's existing selection.
            enable_by_default = std::none_of(state.order.begin(), state.order.end(), [&](const auto& id) {
                return Record(state, id).at("enabled").template get<bool>() &&
                    ReadInstalled(base, root, state, id, false).manifest.feature == "widescreen";
            });
        }
        state.order.push_back(manifest.id);
        state.entries[manifest.id] = {{"version", manifest.version}, {"previous", ""},
            {"enabled", enable_by_default}, {"key", manifest.public_key},
            {"source", manifest.update_url}};
    } else if (manifest.version != old_version) {
        auto& record = state.entries.at(manifest.id);
        record["previous"] = old_key == manifest.public_key ? old_version : std::string{};
        record["version"] = manifest.version;
        record["key"] = manifest.public_key;
        if (record.value("source", std::string{}).empty() && !manifest.update_url.empty())
            record["source"] = manifest.update_url;
    }
    return already_present ? std::optional<fs::path>{} : destination;
}

void MovePayload(const fs::path& payload, const std::optional<fs::path>& destination) {
    if (!destination) return;
    fs::create_directories(destination->parent_path());
    // Security scanners and indexers may briefly hold a freshly extracted
    // directory; retry transient sharing failures before surfacing an error.
    for (int attempt = 0; attempt < 60; ++attempt) {
        std::error_code error;
        fs::rename(payload, *destination, error);
        if (!error) return;
        const bool transient = error.value() == ERROR_ACCESS_DENIED ||
            error.value() == ERROR_SHARING_VIOLATION || error.value() == ERROR_LOCK_VIOLATION;
        if (!transient || attempt == 59)
            throw fs::filesystem_error("rename", payload, *destination, error);
        Sleep(100);
    }
}

#include "package_replacements.inc"

void Promote(const fs::path& base, const fs::path& root, const fs::path& payload,
    const Verified& verified, State& state, bool trust_new_key, bool require_newer,
    const Store::EnsureHost& ensure_host) {
    const auto destination = PreparePromotion(base, root, verified, state, trust_new_key, require_newer);
    const auto& manifest = verified.manifest;
    RetireMergedPackages(base, root, state, {&manifest});
    const auto manifests = ReadManifests(base, root, state, {&manifest});
    ArrangePriority(state, manifests);
    CheckAffectedDependents(state, manifests, {manifest.id});
    if (Record(state, manifest.id).at("enabled").get<bool>()) {
        CheckConflicts(base, root, state, manifest, CachedConflicts(base, root));
        if (ensure_host) ensure_host();
    }
    MovePayload(payload, destination);
}

std::shared_ptr<updater::Transport> Http(const std::shared_ptr<updater::Transport>& transport) {
    return transport ? transport : std::shared_ptr<updater::Transport>(updater::MakeHttpTransport());
}

std::string SignatureUrl(std::string_view url) {
    const auto query = url.find_first_of("?#");
    std::string result(url.substr(0, query));
    result += ".sig";
    if (query != std::string_view::npos) result += url.substr(query);
    return result;
}

CatalogEntry ParseSourceEntry(const Json& item) {
    CatalogEntry result{};
    result.id = Field(item, "id", 96, true);
    result.name = Field(item, "name", 256);
    if (result.name.empty()) result.name = result.id;
    const auto version = item.find("version");
    if (version != item.end() && version->is_string()) {
        const auto& value = version->get_ref<const std::string&>();
        if (ValidVersion(value)) result.version = value;
    }
    result.author = Field(item, "author", 256);
    result.description = Field(item, "description", 8192);
    result.homepage = Field(item, "homepage", 2048);
    result.update_url = Field(item, "update_url", 2048);
    result.public_key = Field(item, "public_key", 128);
    const auto size = item.find("size");
    if (size != item.end() && size->is_number_unsigned()) {
        const auto bytes = size->get<std::uint64_t>();
        if (bytes > 0 && bytes <= kMaxPackage) result.download_size = bytes;
    }
    Require(ValidId(result.id) && (result.homepage.empty() || updater::IsHttpsUrl(result.homepage)) &&
        (result.update_url.empty() || updater::IsHttpsUrl(result.update_url)) &&
        (result.public_key.empty() || ValidHex(result.public_key, 128)), "MOD 来源清单无效。");
    return result;
}

Update ParseUpdateDocument(const Json& doc) {
    Require(doc.is_object() && doc.at("schema") == 1 && doc.at("size").is_number_unsigned(),
        "MOD 更新清单无效。");
    Update result{Field(doc, "id", 96, true), Field(doc, "version", 40, true), Field(doc, "url", 2048, true),
        doc.at("size").get<std::uint64_t>(), Field(doc, "sha256", 64, true), Field(doc, "notes", 8192)};
    Require(ValidId(result.id) && ValidVersion(result.version) && updater::IsHttpsUrl(result.url) &&
        result.size > 0 && result.size <= kMaxPackage && ValidHex(result.sha256, 64),
        "MOD 更新清单中的版本、URL 或完整性信息无效。");
    return result;
}

Update ReadUpdate(updater::Transport& transport, std::string_view source, std::string_view id, std::string_view key) {
    Require(updater::IsHttpsUrl(source), "MOD 更新源必须使用 HTTPS。");
    const auto raw = transport.Get(std::string(source));
    Require(raw.size() <= kMaxDocument, "MOD 更新清单太大。");
    const auto doc = Json::parse(raw);
    const auto update = ParseUpdateDocument(doc);
    Require(update.id == id && Field(doc, "public_key", 128) == key, "更新源的 MOD ID 或作者公钥不匹配。");
    if (!key.empty())
        Require(VerifySignature(key, raw, transport.Get(SignatureUrl(source))), "MOD 更新清单签名无效。");
    return update;
}

std::pair<fs::path, Verified> DownloadVerified(const fs::path& base, const Stage& stage,
    updater::Transport& transport, const Update& update, std::string_view key,
    const Store::TransferProgress& progress, std::size_t index) {
    using Phase = Store::TransferPhase;
    const auto report = [&](Phase phase, std::uint64_t bytes) {
        if (progress) progress(phase, bytes, update.size);
    };
    const auto name = L"update-" + std::to_wstring(index);
    const auto package = stage.directory / (name + L".zip");
    updater::CheckUpdateSpace(stage.directory, update.size);
    report(Phase::downloading, 0);
    transport.Download(update.url, package, update.size, [&](std::uint64_t downloaded) {
        report(Phase::downloading, downloaded);
    });
    report(Phase::verifying, update.size);
    updater::VerifyFile(package, update.size, update.sha256);
    report(Phase::extracting, update.size);
    const auto payload = stage.Unpack(package, L"package", name);
    auto verified = ReadManifest(base, payload, true);
    Require(verified.manifest.id == update.id && verified.manifest.version == update.version &&
        verified.manifest.public_key == key, "下载的 MOD 与更新清单不同。");
    return {payload, std::move(verified)};
}

constexpr std::size_t kMaxCatalogEntries = 1024;
constexpr std::size_t kMaxCatalogAuthors = 64;

struct CatalogAuthor {
    std::string id;
    std::string name;
    std::string homepage;
    std::string url;
    std::string key;
    std::vector<std::string> prefixes;
    bool migrate_legacy = false;

    bool Owns(std::string_view mod_id) const {
        return std::any_of(prefixes.begin(), prefixes.end(),
            [&](const auto& prefix) { return mod_id.starts_with(prefix); });
    }
};

CatalogAuthor ParseCatalogAuthor(const Json& item, const std::vector<CatalogAuthor>& registered) {
    Require(!item.contains("migrate_legacy") || item.at("migrate_legacy").is_boolean(),
        "MOD 作者迁移选项必须为布尔值。");
    CatalogAuthor author{Field(item, "id", 96, true), Field(item, "name", 256, true),
        Field(item, "homepage", 2048), Field(item, "catalog_url", 2048, true),
        Field(item, "public_key", 128, true), {}, item.value("migrate_legacy", false)};
    Require(ValidId(author.id) && ValidHex(author.key, 128) && updater::IsHttpsUrl(author.url) &&
        (author.homepage.empty() || updater::IsHttpsUrl(author.homepage)), "MOD 作者登记信息无效。");
    const auto& prefixes = item.at("prefixes");
    Require(prefixes.is_array() && !prefixes.empty() && prefixes.size() <= 16, "MOD 作者前缀数量无效。");
    for (const auto& value : prefixes) {
        const auto prefix = value.get<std::string>();
        Require(prefix.size() < 96 && prefix.ends_with('.') &&
            ValidId(std::string_view(prefix).substr(0, prefix.size() - 1)), "MOD 作者前缀无效。");
        const auto overlaps = [&](const std::string& other) {
            return prefix.starts_with(other) || other.starts_with(prefix);
        };
        Require(!std::any_of(author.prefixes.begin(), author.prefixes.end(), overlaps), "MOD 作者前缀重叠。");
        for (const auto& other : registered) {
            Require(author.id != other.id && !std::any_of(other.prefixes.begin(), other.prefixes.end(), overlaps),
                "MOD 作者 ID 重复或前缀重叠。");
        }
        author.prefixes.push_back(prefix);
    }
    return author;
}

struct CatalogDocument {
    std::vector<CatalogEntry> entries;
    Json authors;
};

struct CatalogResponse {
    std::string raw;
    std::exception_ptr error;
};

CatalogDocument ParseCatalog(const std::string& text, const CatalogAuthor* author) {
    Require(text.size() <= kMaxDocument, "MOD 目录超过允许大小。");
    auto doc = Json::parse(text);
    Require(doc.is_object() && doc.at("schema") == 1 && doc.at("entries").is_array() &&
        doc.at("entries").size() <= kMaxCatalogEntries, "MOD 目录格式无效。");
    CatalogDocument result;
    if (doc.contains("authors")) {
        Require(!author && doc.at("authors").is_array() && doc.at("authors").size() <= kMaxCatalogAuthors,
            "MOD 作者列表无效或存在嵌套目录。");
        result.authors = std::move(doc.at("authors"));
    }
    std::set<std::string> seen;
    for (const auto& item : doc.at("entries")) {
        auto entry = ParseSourceEntry(item);
        if (author) {
            Require(author->Owns(entry.id), "MOD ID 不在登记的作者前缀内。");
            Require(entry.public_key.empty() || entry.public_key == author->key, "MOD 公钥与作者登记不符。");
            entry.public_key = author->key;
            entry.author = author->name;
            entry.author_homepage = author->homepage;
            if (entry.homepage.empty()) entry.homepage = author->homepage;
        }
        if (!SupportsModId(entry.id)) continue;
        Require(!entry.update_url.empty() && seen.insert(entry.id).second, "目录包含空来源或重复 MOD ID。");
        result.entries.push_back(std::move(entry));
    }
    return result;
}

}  // namespace

Store::Store(fs::path game_root, std::shared_ptr<updater::Transport> transport, EnsureHost ensure_host)
    : game_root_(fs::absolute(std::move(game_root)).lexically_normal()),
      root_(inject::InstalledModsDirectory(game_root_)), transport_(std::move(transport)),
      ensure_host_(std::move(ensure_host)) {}

Store Store::ForGame(const fs::path& executable, const fs::path& manager_directory) {
    return ForGame(executable, manager_directory, {});
}

Store Store::ForGame(const fs::path& executable, const fs::path& manager_directory,
                     std::shared_ptr<updater::Transport> transport) {
    const auto game = fs::weakly_canonical(executable);
    return Store(game.parent_path(), std::move(transport), [game, manager_directory] {
        std::string error;
        if (!EnsureProxy(game, manager_directory, error)) {
            throw std::runtime_error("D3D9 宿主安装失败：" + error);
        }
    });
}

std::vector<Installed> Store::List() const {
    const auto state = LoadState(game_root_, root_);
    auto manifests = ReadManifests(game_root_, root_, state);
    const auto registered = ReadCachedConflicts();
    const auto enabled = EnabledManifests(state, manifests);
    auto priority = SortDependencies(state.order, enabled, false);
    const auto registration = SortDependencies(state.order, enabled, true);
    const std::set<std::string> invalid_dependencies(registration.blocked.begin(), registration.blocked.end());
    const std::set<std::string> invalid_priority(priority.blocked.begin(), priority.blocked.end());
    priority.sorted.insert(priority.sorted.end(), priority.blocked.begin(), priority.blocked.end());
    std::vector<Installed> result;
    result.reserve(state.order.size());
    Manifests selected;
    for (const auto& id : priority.sorted) {
        if (!SupportsModId(id)) continue;
        auto installed = ReadInstalled(game_root_, root_, state, id, false);
        if (installed.error.empty()) {
            if (invalid_dependencies.contains(id)) installed.dependency_issue = "MOD 依赖存在循环。";
            else if (invalid_priority.contains(id)) installed.dependency_issue = "MOD 优先级约束存在循环。";
            else installed.dependency_issue = DependencyIssue(state, manifests, installed.manifest);
            if (installed.enabled && installed.dependency_issue.empty()) {
                for (const auto& [other_id, other] : selected) {
                    (void)other_id;
                    if (auto message = ConflictMessage(installed.manifest, other, registered)) {
                        installed.conflict_issue = std::move(*message);
                        break;
                    }
                }
                if (installed.conflict_issue.empty()) selected.emplace(id, installed.manifest);
            }
        }
        result.push_back(std::move(installed));
    }
    return result;
}

std::vector<Installed> Store::Active(std::string_view build_id) const {
    const auto state = LoadState(game_root_, root_);
    const auto registered = ReadCachedConflicts();
    const auto manifests = ReadManifests(game_root_, root_, state);
    const auto priority = SortDependencies(state.order, EnabledManifests(state, manifests), false);
    Manifests candidates;
    std::vector<Installed> verified;
    std::vector<std::string> order;
    for (const auto& id : priority.sorted) {
        if (!SupportsModId(id) || !Record(state, id).at("enabled").get<bool>()) continue;
        auto installed = ReadInstalled(game_root_, root_, state, id, true);
        if (!installed.error.empty() || !IsCompatible(installed.manifest, build_id)) continue;
        candidates.emplace(id, installed.manifest);
        order.push_back(id);
        verified.push_back(std::move(installed));
    }
    const auto registration = SortDependencies(order, candidates, true);
    const std::set<std::string> cyclic(registration.blocked.begin(), registration.blocked.end());
    const auto omit_missing = [&](const Installed& installed) {
        return cyclic.contains(installed.manifest.id) || !DependencyIssue(state, candidates, installed.manifest).empty();
    };
    std::vector<Installed> result;
    Manifests selected;
    for (auto& installed : verified) {
        if (omit_missing(installed) || std::any_of(selected.begin(), selected.end(), [&](const auto& entry) {
            return HasConflict(entry.second, installed.manifest, registered);
        })) continue;
        selected.emplace(installed.manifest.id, installed.manifest);
        result.push_back(std::move(installed));
    }
    std::erase_if(result, [&](const auto& item) {
        return !DependencyIssue(state, selected, item.manifest).empty();
    });
    return result;
}

void Store::SetEnabled(std::string_view id, bool enabled) {
    StoreLock lock(game_root_, root_);
    auto state = LoadState(game_root_, root_);
    auto& record = Record(state, id);
    const auto manifests = ReadManifests(game_root_, root_, state);
    const auto old_registration = SortDependencies(state.order, EnabledManifests(state, manifests), true);
    record["enabled"] = enabled;
    if (enabled) {
        const auto current = ReadInstalled(game_root_, root_, state, std::string(id), true);
        if (!current.error.empty()) throw std::runtime_error(current.error);
        if (current.manifest.feature == "widescreen") {
            for (const auto& [other_id, other] : manifests) {
                if (other_id != id && other.feature == "widescreen" &&
                    Record(state, other_id).value("enabled", false)) {
                    Record(state, other_id)["enabled"] = false;
                    CheckDependents(state, manifests, other_id);
                }
            }
        }
        ArrangePriority(state, manifests);
        CheckEnabledDependencies(state, manifests, current.manifest);
        CheckConflicts(game_root_, root_, state, current.manifest, ReadCachedConflicts());
        if (ensure_host_) ensure_host_();
    } else {
        // Already-inactive cyclic graphs must be recoverable one MOD at a time.
        if (std::find(old_registration.blocked.begin(), old_registration.blocked.end(), id) ==
            old_registration.blocked.end()) CheckDependents(state, manifests, id);
    }
    SaveState(root_, state);
}

EnablePlan Store::PlanEnable(std::string_view id) const {
    const auto state = LoadState(game_root_, root_);
    return PlanEnableImpl(game_root_, root_, state, id, false);
}

void Store::EnableWithPlan(std::string_view id) {
    StoreLock lock(game_root_, root_);
    auto state = LoadState(game_root_, root_);
    const auto plan = PlanEnableImpl(game_root_, root_, state, id, true);
    if (!plan.missing.empty()) throw std::runtime_error(plan.missing.front().detail);
    const auto manifests = ReadManifests(game_root_, root_, state);
    for (const auto& item : plan.disable) Record(state, item.id)["enabled"] = false;
    for (const auto& dependency : plan.enable) Record(state, dependency)["enabled"] = true;
    Record(state, id)["enabled"] = true;
    ArrangePriority(state, manifests);
    const auto registered = ReadCachedConflicts();
    std::vector<const Manifest*> enabled;
    for (const auto& [mod_id, manifest] : manifests) {
        if (!Record(state, mod_id).at("enabled").get<bool>()) continue;
        CheckEnabledDependencies(state, manifests, manifest);
        enabled.push_back(&manifest);
    }
    for (std::size_t i = 0; i < enabled.size(); ++i) {
        for (std::size_t j = i + 1; j < enabled.size(); ++j) {
            if (auto message = ConflictMessage(*enabled[i], *enabled[j], registered))
                throw std::runtime_error(*message);
        }
    }
    if (ensure_host_) ensure_host_();
    SaveState(root_, state);
}

void Store::DisableAll() {
    StoreLock lock(game_root_, root_);
    auto state = LoadState(game_root_, root_);
    for (auto& item : state.entries.items()) item.value()["enabled"] = false;
    SaveState(root_, state);
}

void Store::Move(std::string_view id, int offset) {
    StoreLock lock(game_root_, root_);
    auto state = LoadState(game_root_, root_);
    const auto manifests = ReadManifests(game_root_, root_, state);
    ArrangePriority(state, manifests);
    const auto it = std::find(state.order.begin(), state.order.end(), id);
    Require(it != state.order.end(), "找不到已安装的 MOD。");
    const auto from = static_cast<int>(it - state.order.begin());
    const auto to = std::clamp(static_cast<long long>(from) + offset,
        0LL, static_cast<long long>(state.order.size() - 1));
    if (to == from) return;
    auto value = *it;
    state.order.erase(it);
    state.order.insert(state.order.begin() + static_cast<std::ptrdiff_t>(to), value);
    if (const auto moving = manifests.find(value); moving != manifests.end()) {
        for (auto i = std::min(from, static_cast<int>(to)); i <= std::max(from, static_cast<int>(to)); ++i) {
            if (i == to) continue;
            const auto other = manifests.find(state.order[i]);
            if (other == manifests.end()) continue;
            if (!Record(state, value).at("enabled").get<bool>() ||
                !Record(state, other->first).at("enabled").get<bool>()) continue;
            const auto error = i < to ? PriorityOrderError(other->second, moving->second)
                                      : PriorityOrderError(moving->second, other->second);
            if (!error.empty()) throw std::runtime_error(error);
        }
    }
    SaveState(root_, state);
}

void Store::Rollback(std::string_view id) {
    StoreLock lock(game_root_, root_);
    auto state = LoadState(game_root_, root_);
    auto& record = Record(state, id);
    const auto previous = record.value("previous", std::string{});
    Require(!previous.empty(), "没有可回滚的 MOD 版本。");
    const auto old = ReadManifest(game_root_, VersionDirectory(root_, id, previous), true).manifest;
    Require(old.id == id && old.version == previous && old.public_key == record.value("key", std::string{}),
        "回滚版本与已确认的作者公钥不匹配。");
    RestoreMergedPackages(game_root_, root_, state, old);
    record["previous"] = record.at("version").get<std::string>();
    record["version"] = previous;
    RetireMergedPackages(game_root_, root_, state, {&old});
    if (record.at("enabled").get<bool>()) CheckConflicts(game_root_, root_, state, old, ReadCachedConflicts());
    const auto manifests = ReadManifests(game_root_, root_, state, {&old});
    CheckDependents(state, manifests, id, previous);
    CheckAffectedDependents(state, manifests, {old.id});
    ArrangePriority(state, manifests);
    SaveState(root_, state);
}

void Store::Uninstall(std::string_view id, bool purge_settings) {
    StoreLock lock(game_root_, root_);
    auto state = LoadState(game_root_, root_);
    Record(state, id);
    CheckDependents(state, ReadManifests(game_root_, root_, state), id);
    Require(!updater::IsGameRunning(game_root_), "请退出游戏后再卸载 MOD。");

    Stage stage(game_root_, root_);
    struct Removal {
        fs::path source;
        fs::path staged;
        bool moved = false;
    };
    const auto settings = SettingsPath(root_, id);
    std::vector<Removal> removals{{settings.parent_path() / L"versions", stage.directory / L"versions"}};
    if (purge_settings) removals.push_back({settings, stage.directory / L"settings.json"});
    for (const auto& removal : removals) {
        CheckPath(game_root_, removal.source);
        CheckPath(game_root_, removal.staged);
    }
    state.entries.erase(std::string(id));
    std::erase(state.order, id);
    try {
        for (auto& removal : removals) {
            if (!fs::exists(removal.source)) continue;
            fs::rename(removal.source, removal.staged);
            removal.moved = true;
        }
        SaveState(root_, state);
    } catch (...) {
        bool restored = true;
        for (auto item = removals.rbegin(); item != removals.rend(); ++item) {
            if (!item->moved) continue;
            std::error_code error;
            fs::rename(item->staged, item->source, error);
            if (error) restored = false;
        }
        if (!restored) {
            stage.Preserve();
            throw std::runtime_error("MOD 卸载未完成，恢复文件保存在 " + updater::Utf8(stage.directory.wstring()));
        }
        throw;
    }
}

std::string Store::ReadSupportImage(std::string_view id, std::string_view version, std::string_view path) const {
    const auto state = LoadState(game_root_, root_);
    const auto mod = ReadInstalled(game_root_, root_, state, std::string(id), false);
    Require(mod.error.empty() && mod.manifest.version == version, "MOD 版本已变化或无法读取。");
    Require(DeclaresSupportImage(mod.manifest, path), "MOD 未声明这张图片。");
    const auto file = std::find_if(mod.manifest.files.begin(), mod.manifest.files.end(), [&](const File& item) {
        return item.path == path;
    });
    Require(file != mod.manifest.files.end(), "MOD 文件清单缺少这张图片。");
    const auto target = mod.directory / fs::path(updater::Wide(file->path));
    CheckPath(game_root_, target);
    auto bytes = Read(target, kMaxSupportImage);
    const auto digest = HashBytes(bytes);
    Require(digest && bytes.size() == file->size, "MOD 图片校验失败。");
    for (std::size_t i = 0; i < digest->size(); ++i) {
        Require((*digest)[i] == HexValue(file->sha256[2 * i]) * 16 + HexValue(file->sha256[2 * i + 1]),
            "MOD 图片校验失败。");
    }
    return bytes;
}

Json Store::ReadSettings(std::string_view id) const {
    Record(LoadState(game_root_, root_), id);
    return LoadSettings(game_root_, root_, id);
}

void Store::WriteSettings(std::string_view id, const Json& settings, bool merge) {
    StoreLock lock(game_root_, root_);
    const auto state = LoadState(game_root_, root_);
    const auto previous = ReadInstalled(game_root_, root_, state, std::string(id), false);
    if (!previous.error.empty()) throw std::runtime_error(previous.error);
    Require(settings.is_object(), "MOD 设置必须为 JSON 对象。");
    auto next = merge ? previous.settings : settings;
    if (merge) next.update(settings);
    for (const auto& [key, value] : next.items()) {
        std::string error;
        const auto old = previous.settings.find(key);
        if (!ValidatePanelValue(previous.manifest.panel, key, value, error) &&
            (old == previous.settings.end() || *old != value)) throw std::runtime_error(error);
    }
    const auto text = next.dump(2);
    Require(text.size() <= kMaxDocument, "MOD 设置超过允许大小。");
    const auto path = SettingsPath(root_, id);
    CheckPath(game_root_, path);
    AtomicWrite(path, text);
}

std::string Store::PinnedKey(std::string_view id) const {
    const auto state = LoadState(game_root_, root_);
    if (!state.entries.contains(id)) return {};
    return Record(state, id).value("key", std::string{});
}

Manifest Store::InspectPackage(const fs::path& zip) const {
    Stage stage(game_root_, root_);
    return ReadManifest(game_root_, stage.Unpack(zip, L"package"), true).manifest;
}

void Store::InstallPackage(const fs::path& zip, bool trust_new_native_key) {
    Stage stage(game_root_, root_);
    const auto payload = stage.Unpack(zip, L"package");
    const auto verified = ReadManifest(game_root_, payload, true);
    StoreLock lock(game_root_, root_);
    auto state = LoadState(game_root_, root_);
    Promote(game_root_, root_, payload, verified, state, trust_new_native_key, false, ensure_host_);
    SaveState(root_, state);
}

void Store::InstallPackage(const fs::path& zip, const AuthorApproval& approval) {
    Stage stage(game_root_, root_);
    const auto payload = stage.Unpack(zip, L"package");
    const auto verified = ReadManifest(game_root_, payload, true);
    const auto& manifest = verified.manifest;
    Require(!manifest.public_key.empty() && manifest.id == approval.id &&
        manifest.public_key == approval.public_key, "MOD 的 ID 或公钥与已确认的包不一致。");
    StoreLock lock(game_root_, root_);
    auto state = LoadState(game_root_, root_);
    Promote(game_root_, root_, payload, verified, state, true, false, ensure_host_);
    SaveState(root_, state);
}

namespace {

using BundledPackages = std::vector<std::pair<fs::path, Verified>>;

BundledPackages ReadBundle(const fs::path& base, const fs::path& zip, const Stage& stage) {
    const auto bundle = stage.Unpack(zip, L"bundle");
    const auto description = bundle / L"bundle.json";
    std::vector<fs::path> paths;
    if (fs::exists(description)) {
        const auto doc = Json::parse(Read(description));
        Require(doc.is_object() && doc.at("schema") == 1, "MOD 套装清单无效。");
        if (doc.contains("packages") && doc.at("packages").is_array()) {
            for (const auto& read_entry : doc.at("packages")) {
                const auto path = read_entry.is_string() ? read_entry.get<std::string>() :
                    Field(read_entry, "file", 800, true);
                SafeRelative(path);
                Require(path.find('/') == std::string::npos && Fold(fs::path(updater::Wide(path)).extension().wstring()) == L".ZIP",
                    "MOD 套装包含无效包路径。");
                paths.push_back(bundle / fs::path(updater::Wide(path)));
            }
        }
    }
    if (paths.empty()) {
        for (const auto& entry : fs::directory_iterator(bundle))
            if (Fold(entry.path().extension().wstring()) == L".ZIP") paths.push_back(entry.path());
        std::sort(paths.begin(), paths.end());
    }
    Require(!paths.empty() && paths.size() <= 40, "MOD 套装包数量无效。");
    std::set<std::string> seen;
    BundledPackages packages;
    std::uint64_t expanded = 0;
    for (const auto& path : paths) {
        const auto destination = stage.Unpack(path, L"package", std::to_wstring(packages.size()));
        auto verified = ReadManifest(base, destination, true);
        Require(seen.insert(verified.manifest.id).second && verified.manifest.kind == "official",
            "推荐套装必须只包含各不相同的官方功能。");
        for (const auto& file : verified.manifest.files) {
            Require(file.size <= kMaxBundleExpanded - expanded, "MOD 套装解压大小超过限制。");
            expanded += file.size;
        }
        packages.emplace_back(destination, std::move(verified));
    }
    return packages;
}

void ValidateBundleApprovals(const BundledPackages& packages, const std::vector<AuthorApproval>& approvals) {
    std::set<std::string> seen;
    for (const auto& approval : approvals) {
        const auto found = std::find_if(packages.begin(), packages.end(), [&](const auto& item) {
            const auto& manifest = item.second.manifest;
            return !manifest.public_key.empty() && manifest.id == approval.id &&
                manifest.public_key == approval.public_key;
        });
        Require(found != packages.end() && seen.insert(approval.id).second,
            "MOD 套装中的作者公钥与确认记录不一致。");
    }
}

void CheckBundleConflicts(const fs::path& base, const fs::path& root,
    const State& state, const BundledPackages& packages) {
    const auto registered = CachedConflicts(base, root);
    for (const auto& item : packages) {
        const auto& manifest = item.second.manifest;
        if (!Record(state, manifest.id).at("enabled").get<bool>()) continue;
        for (const auto& id : state.order) {
            if (id == manifest.id || !Record(state, id).at("enabled").get<bool>()) continue;
            const auto bundled = std::find_if(packages.begin(), packages.end(), [&](const auto& other) {
                return other.second.manifest.id == id;
            });
            if (bundled != packages.end()) {
                const auto& other = bundled->second.manifest;
                if (auto message = ConflictMessage(manifest, other, registered))
                    throw std::runtime_error(*message);
            } else {
                const auto other = ReadInstalled(base, root, state, id, false);
                if (other.error.empty()) {
                    if (auto message = ConflictMessage(manifest, other.manifest, registered))
                        throw std::runtime_error(*message);
                }
            }
        }
    }
}

void CommitPackages(const fs::path& root, const State& state, const BundledPackages& packages,
                    const std::vector<std::optional<fs::path>>& destinations) {
    std::vector<std::size_t> moved;
    moved.reserve(destinations.size());
    try {
        for (std::size_t index = 0; index < packages.size(); ++index) {
            const auto& destination = destinations[index];
            MovePayload(packages[index].first, destination);
            if (destination) moved.push_back(index);
        }
        SaveState(root, state);
    } catch (...) {
        std::error_code error;
        for (const auto index : moved) fs::rename(*destinations[index], packages[index].first, error);
        throw;
    }
}

#include "update_dependencies.inc"

}  // namespace

std::vector<Manifest> Store::InspectBundle(const fs::path& zip) const {
    const Stage stage(game_root_, root_);
    auto packages = ReadBundle(game_root_, zip, stage);
    std::vector<Manifest> entries;
    entries.reserve(packages.size());
    for (auto& item : packages) entries.push_back(std::move(item.second.manifest));
    return entries;
}

void Store::InstallBundle(const fs::path& zip, const std::vector<AuthorApproval>& approvals) {
    InstallBundleImpl(zip, approvals, false);
}

bool Store::InstallInitialBundle(const fs::path& zip, const std::vector<AuthorApproval>& approvals) {
    return InstallBundleImpl(zip, approvals, true);
}

bool Store::InstallBundleImpl(const fs::path& zip, const std::vector<AuthorApproval>& approvals,
                              bool only_without_state) {
    const auto state_path = root_ / L"state.json";
    const auto has_state = [&] {
        CheckPath(game_root_, state_path);
        return fs::exists(state_path);
    };
    if (only_without_state && has_state()) return false;

    const Stage stage(game_root_, root_);
    const auto packages = ReadBundle(game_root_, zip, stage);
    ValidateBundleApprovals(packages, approvals);
    StoreLock lock(game_root_, root_);
    if (only_without_state && has_state()) return false;
    auto state = LoadState(game_root_, root_);
    std::vector<std::optional<fs::path>> destinations;
    std::vector<const Manifest*> replacements;
    destinations.reserve(packages.size());
    for (const auto& item : packages) {
        const auto& verified = item.second;
        const auto& manifest = verified.manifest;
        const bool approved = std::any_of(approvals.begin(), approvals.end(), [&](const auto& approval) {
            return approval.id == manifest.id && approval.public_key == manifest.public_key;
        });
        destinations.push_back(PreparePromotion(game_root_, root_, verified, state, approved, false));
        replacements.push_back(&manifest);
    }
    RetireMergedPackages(game_root_, root_, state, replacements);
    const auto manifests = ReadManifests(game_root_, root_, state, replacements);
    ArrangePriority(state, manifests);
    std::set<std::string, std::less<>> changed;
    for (const auto* manifest : replacements) changed.insert(manifest->id);
    CheckAffectedDependents(state, manifests, changed);
    CheckBundleConflicts(game_root_, root_, state, packages);
    if (ensure_host_ && std::any_of(packages.begin(), packages.end(), [&](const auto& item) {
            return Record(state, item.second.manifest.id).at("enabled").template get<bool>();
        })) {
        ensure_host_();
    }

    CommitPackages(root_, state, packages, destinations);
    return true;
}

std::optional<Update> Store::CheckUpdate(std::string_view id) const {
    const auto state = LoadState(game_root_, root_);
    const auto& record = Record(state, id);
    const auto source = CurrentOfficialFeed(record.value("source", std::string{}), id);
    if (source.empty()) return {};
    const auto update = ReadUpdate(*Http(transport_), source, id, record.value("key", std::string{}));
    if (!updater::IsNewerVersion(update.version, record.at("version").get<std::string>())) return {};
    return update;
}

std::vector<Update> Store::InstallUpdate(const Update& selected, const TransferProgress& progress) {
    const auto state = LoadState(game_root_, root_);
    const auto& record = Record(state, selected.id);
    const auto source = CurrentOfficialFeed(record.value("source", std::string{}), selected.id);
    const auto key = record.value("key", std::string{});
    auto transport = Http(transport_);
    const auto live = ReadUpdate(*transport, source, selected.id, key);
    Require(live.version == selected.version && live.sha256 == selected.sha256, "作者已更换更新包，请重新检查更新。");
    return DownloadAndInstall(*this, update_hooks_, game_root_, root_, *transport, live, key, source, false, true, ensure_host_, progress);
}

void Store::SetUpdateSource(std::string_view id, std::string_view https_url) {
    Require(https_url.empty() || updater::IsHttpsUrl(https_url), "MOD 更新源必须使用 HTTPS。");
    StoreLock lock(game_root_, root_);
    auto state = LoadState(game_root_, root_);
    Record(state, id)["source"] = https_url;
    SaveState(root_, state);
}

std::vector<CatalogEntry> Store::ReadCatalog(std::string_view https_url,
                                             std::vector<std::string>* warnings) const {
    return ReadCatalogImpl(https_url, warnings, false);
}

std::vector<CatalogEntry> Store::ReadCachedCatalog(std::string_view https_url) const {
    return ReadCatalogImpl(https_url, nullptr, true);
}

std::vector<ConflictGroup> Store::ReadCachedConflicts() const {
    return CachedConflicts(game_root_, root_);
}

std::vector<ConflictGroup> Store::ReadConflicts(std::vector<std::string>* warnings) const {
    const auto warn = [&](std::string message) {
        if (warnings) warnings->push_back(std::move(message));
    };
    const auto path = root_ / L"conflicts.json";
    CheckPath(game_root_, path);
    const auto read_cache = [&] {
        const auto cached = Json::parse(Read(path, kMaxDocument * 2 + 4096));
        Require(cached.is_object() && cached.contains("url") && cached.at("url").is_string() &&
            cached.at("url").get_ref<const std::string&>() == kOfficialConflictsUrl &&
            cached.contains("conflicts") && cached.at("conflicts").is_string(),
            "冲突登记缓存来源不匹配。");
        return ParseConflicts(cached.at("conflicts").get_ref<const std::string&>(), warnings);
    };
    std::string raw;
    std::vector<ConflictGroup> groups;
    try {
        raw = Http(transport_)->Get(kOfficialConflictsUrl);
        groups = ParseConflicts(raw, warnings);
    } catch (const std::exception&) {
        if ((transport_ && transport_->Cancelled()) || !fs::exists(path)) throw;
        auto cached = read_cache();
        warn("冲突登记暂不可用，已使用缓存。");
        return cached;
    }
    try {
        StoreLock lock(game_root_, root_);
        AtomicWrite(path, Json{{"url", kOfficialConflictsUrl}, {"conflicts", std::move(raw)}}.dump());
    } catch (const std::exception&) {
        warn("冲突登记缓存写入失败。");
    }
    return groups;
}

std::vector<CatalogEntry> Store::ReadCatalogImpl(std::string_view https_url,
                                                 std::vector<std::string>* warnings, bool cache_only) const {
    Require(updater::IsHttpsUrl(https_url), "MOD 目录地址必须使用 HTTPS。");
    const auto warn = [&](std::string message) {
        if (warnings) warnings->push_back(std::move(message));
    };
    // The official registry is fetched together with the official catalog so
    // both stay in sync; other catalogs never refresh the conflict cache.
    if (!cache_only && https_url == kOfficialCatalogUrl) {
        try {
            (void)ReadConflicts(warnings);
        } catch (const std::exception& error) {
            if (transport_ && transport_->Cancelled()) throw;
            warn(std::string("冲突登记暂不可用：") + error.what());
        }
    }
    // Cache individual documents, never the merged list. A fresh registry can
    // revoke an author or narrow its prefixes even when that author is offline.
    const auto fetch = [&](const CatalogAuthor* author, CatalogResponse response) {
        const auto path = root_ / (author ? "catalog-author-" + author->id + ".json" : "catalog.json");
        CheckPath(game_root_, path);
        const auto url = author ? author->url : std::string(https_url);
        const auto label = author ? author->name : std::string("MOD");
        const auto read_cache = [&] {
            const auto cached = Json::parse(Read(path, kMaxDocument * 2 + 4096));
            Require(cached.at("url") == url && (!author || cached.at("public_key") == author->key),
                "MOD 目录缓存来源或公钥不匹配。");
            return ParseCatalog(cached.at("catalog").get_ref<const std::string&>(), author);
        };
        if (cache_only) return read_cache();
        CatalogDocument result;
        try {
            if (response.error) std::rethrow_exception(response.error);
            if (!author || transport_) response.raw = Http(transport_)->Get(url);
            result = ParseCatalog(response.raw, author);
        } catch (const std::exception&) {
            if ((transport_ && transport_->Cancelled()) || !fs::exists(path)) throw;
            result = read_cache();
            warn(label + " 目录暂不可用，已使用缓存。");
            return result;
        }
        try {
            Json cache{{"url", url}, {"catalog", std::move(response.raw)}};
            if (author) cache["public_key"] = author->key;
            StoreLock lock(game_root_, root_);
            AtomicWrite(path, cache.dump());
        } catch (const std::exception&) {
            warn(label + " 目录缓存写入失败。");
        }
        return result;
    };

    auto catalog = fetch(nullptr, {});
    std::vector<CatalogAuthor> registered;
    for (const auto& item : catalog.authors) {
        try {
            registered.push_back(ParseCatalogAuthor(item, registered));
        } catch (const std::exception& error) {
            warn("已跳过无效的 MOD 作者登记：" + std::string(error.what()));
        }
    }

    // Only independent HTTP clients can overlap. Injected transports may
    // maintain request state, so use them on the calling thread exclusively.
    std::vector<CatalogResponse> responses(registered.size());
    if (!cache_only && !transport_) {
        ForEachIndex(registered.size(), [&](std::size_t i) {
            try {
                responses[i].raw = updater::MakeHttpTransport()->Get(registered[i].url);
            } catch (...) {
                responses[i].error = std::current_exception();
            }
        });
    }

    // Validation, cache writes and diagnostics stay in registration order.
    // Reserve additions separately: a later migration can free legacy slots.
    std::map<std::string, CatalogEntry*> legacy;
    for (auto& entry : catalog.entries) legacy.emplace(entry.id, &entry);
    std::set<std::string> withdrawn;
    std::vector<CatalogEntry> additions;
    bool truncated = false;
    for (std::size_t i = 0; i < registered.size(); ++i) {
        const auto& author = registered[i];
        try {
            auto child = fetch(&author, std::move(responses[i]));
            // Only a valid document (including a matching cache) may withdraw
            // flat listings. An empty list is an intentional withdrawal.
            if (author.migrate_legacy) {
                for (const auto& [id, entry] : legacy) {
                    if (entry->public_key == author.key && author.Owns(id)) withdrawn.insert(id);
                }
            }
            for (auto& entry : child.entries) {
                if (auto found = legacy.find(entry.id); found != legacy.end()) {
                    if (withdrawn.erase(entry.id)) *found->second = std::move(entry);
                    continue;
                }
                if (additions.size() == kMaxCatalogEntries) truncated = true;
                else additions.push_back(std::move(entry));
            }
        } catch (const std::exception& error) {
            if (!cache_only && transport_ && transport_->Cancelled()) throw;
            warn("已跳过 " + author.name + " 的 MOD 目录：" + error.what());
        }
    }
    std::erase_if(catalog.entries, [&](const auto& entry) { return withdrawn.contains(entry.id); });
    for (auto& entry : additions) {
        if (catalog.entries.size() == kMaxCatalogEntries) {
            truncated = true;
            break;
        }
        catalog.entries.push_back(std::move(entry));
    }
    if (truncated) warn("MOD 目录条目过多，已忽略超出上限的条目。");
    return std::move(catalog.entries);
}

Update Store::ReadCatalogUpdate(const CatalogEntry& entry) const {
    auto transport = Http(transport_);
    return ReadUpdate(*transport, entry.update_url, entry.id, entry.public_key);
}

CatalogEntry Store::InspectSource(std::string_view https_url) const {
    Require(updater::IsHttpsUrl(https_url), "MOD 更新源必须使用 HTTPS。");
    auto transport = Http(transport_);
    const auto raw = transport->Get(std::string(https_url));
    Require(raw.size() <= kMaxDocument, "MOD 更新清单太大。");
    const auto doc = Json::parse(raw);
    auto entry = ParseSourceEntry(doc);
    Require(SupportsModId(entry.id), "此版本不支持该官方 MOD。");
    entry.update_url = https_url;
    entry.download_size = ParseUpdateDocument(doc).size;
    if (!entry.public_key.empty())
        Require(VerifySignature(entry.public_key, raw, transport->Get(SignatureUrl(https_url))),
            "MOD 更新清单签名无效。");
    return entry;
}

void Store::InstallFromCatalog(const CatalogEntry& entry, bool trust_new_native_key,
                               const TransferProgress& progress) {
    auto transport = Http(transport_);
    const auto update = ReadUpdate(*transport, entry.update_url, entry.id, entry.public_key);
    DownloadAndInstall(*this, update_hooks_, game_root_, root_, *transport, update, entry.public_key,
        entry.update_url, trust_new_native_key, false, ensure_host_, progress);
}

}  // namespace pal4::mods
