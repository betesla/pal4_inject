#include "../src/mods/store.h"
#include "../src/launcher/update_client.h"
#include "../src/launcher/update_manifest.h"
#include "pal4inject/inject_settings.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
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
    std::map<std::string, std::string> documents;
    std::map<std::string, fs::path> downloads;
    void Cancel() override {}
    void Reset() override {}
    bool Cancelled() const override { return false; }
    std::string Get(const std::string& url) override { return documents.at(url); }
    void Download(const std::string& url, const fs::path& path, std::uint64_t size,
        const std::function<void(float)>& progress) override {
        Check(fs::file_size(downloads.at(url)) == size, "wrong requested size");
        fs::copy_file(downloads.at(url), path);
        progress(1.0F);
    }
};

void TestInstall() {
    Fixture fixture;
    auto transport = std::make_shared<Offline>();
    mods::Store store(fixture.root, transport);
    const std::string source = "https://example.invalid/update.json";
    const std::string url = "https://example.invalid/mod.zip";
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

    auto next = alpha;
    next["version"] = "1.1.0";
    const auto update_path = fixture.root / L"next.zip";
    Write(update_path, Package(next));
    transport->documents[source] = Json{{"schema", 1}, {"id", "test.alpha"}, {"version", "1.1.0"}, {"url", url},
        {"size", fs::file_size(update_path)}, {"sha256", updater::Sha256(update_path)}}.dump();
    transport->downloads[url] = update_path;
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
        Check(BCryptHash(sha_, nullptr, 0, reinterpret_cast<PUCHAR>(bytes.data()),
            static_cast<ULONG>(bytes.size()), digest.data(), static_cast<ULONG>(digest.size())) >= 0 &&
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
        Write(suite, Zip({{"a.p4mod.zip", Package(wide)}, {"b.p4mod.zip", adapter}}));
    };
    write_suite(author);
    const auto inspected = store.InspectBundle(suite);
    Check(inspected.size() == 2 && inspected[1].entry == entry && inspected[1].public_key == author.Public(),
        "signed official adapter inspection failed");
    Rejects([&] { store.InstallBundle(suite); }, "official executable installed without author approval");
    Rejects([&] { store.InstallBundle(suite, {{"pal4plus.four_party", rotated.Public()}}); },
        "official executable accepted an unapproved key");
    Check(store.List().empty(), "rejected bundle published MOD state");
    Check(!fs::exists(fixture.root / L"pal4_inject/mods/pal4plus.widescreen/versions/1.0.0"),
        "unsigned package promoted before validating full bundle");
    store.InstallBundle(suite, {{"pal4plus.four_party", author.Public()}});
    Check(store.List().size() == 2 && store.PinnedKey("pal4plus.four_party") == author.Public(),
        "approved official key was not pinned");
    store.InstallBundle(suite);

    four["version"] = "1.1.0";
    four["public_key"] = rotated.Public();
    write_suite(rotated);
    Rejects([&] { store.InstallBundle(suite); }, "official executable key rotated without approval");
    const auto rotated_version = fixture.root / L"pal4_inject/mods/pal4plus.four_party/versions/1.1.0";
    Check(!fs::exists(rotated_version), "unapproved rotated payload was promoted");

    const auto state_file = fixture.root / L"pal4_inject/mods/state.json";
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

void TestBundleMigration() {
    Fixture fixture;
    mods::Store store(fixture.root);
    auto four = Document("pal4plus.four_party");
    four["kind"] = "official"; four["feature"] = "four_party";
    auto sound = Document("pal4plus.dialogue_volume");
    sound["kind"] = "official"; sound["feature"] = "dialogue_volume"; sound["default_enabled"] = true;
    sound["panel"] = Json::array({{{"fields", Json::array({
        {{"id", "volume"}, {"label", "Volume"}, {"type", "int"}, {"default", 100}, {"min", 0}, {"max", 300}}
    })}}});
    const auto suite = fixture.root / L"suite.zip";
    Write(suite, Zip({{"four.p4mod.zip", Package(four)}, {"sound.p4mod.zip", Package(sound)}}));
    fs::create_directories(fixture.root / L"pal4_inject");
    const auto legacy_file = fixture.root / L"pal4_inject/inject_settings.ini";
    pal4::inject::InjectPersistedSettings previous{};
    previous.gi_talk_volume = 0.7F;
    previous.four_party_combat = true;
    std::string error;
    Check(pal4::inject::SaveInjectPersistedSettings(legacy_file, previous, &error), "cannot create legacy settings");
    const auto original_hash = updater::Sha256(legacy_file);
    store.InstallBundle(suite);
    Check(store.Active("pal4_rw_11").size() == 2, "legacy enable settings not migrated");
    Check(store.ReadSettings("pal4plus.dialogue_volume").at("volume") == 70.F, "legacy volume not migrated");
    store.SetEnabled("pal4plus.four_party", false);
    store.WriteSettings("pal4plus.dialogue_volume", Json{{"volume", 42}});
    store.InstallBundle(suite);
    Check(store.Active("pal4_rw_11").size() == 1, "repeat bundle replaced choice");
    Check(store.ReadSettings("pal4plus.dialogue_volume").at("volume") == 42, "repeat bundle replaced settings");
    Check(updater::Sha256(legacy_file) == original_hash, "legacy config was modified");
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
        TestBundleMigration();
        TestDeclaredConflicts();
        TestSignature();
        TestOfficialBundleApproval();
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
