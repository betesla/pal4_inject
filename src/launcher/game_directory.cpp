#include "game_directory.h"

#include "../mods/game_profile.h"
#include "nlohmann/json.hpp"
#include "update_installer.h"

#include <tlhelp32.h>

#include <algorithm>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pal4::inject::launcher {
namespace {

namespace fs = std::filesystem;
using Json = nlohmann::json;

constexpr wchar_t kManifestName[] = L"rootelse.manifest";
constexpr DWORD kMaxManifestBytes = 8 * 1024 * 1024;
constexpr std::wstring_view kKeptDirectories[]{L"save", L"mss", L"mods", L"gamedata"};
constexpr std::wstring_view kKeptFiles[]{
    L"OIRAMLOOK.dll", L"Mss32.dll", L"d3d9.dll", L"CEGUIBase.dll", L"binkw32.dll",
    L"PAL4Mods.exe", L"Uninstall-PAL4Mods.exe", L"PAL4.exe", L"PAL4-LAA.exe", L"pal4Logfile.log", L"pal4Exception.log",
    L"CombatNSkill.log", L"CEGUI.log", L"pal4.set", L"config.cfg", L"config.cfg.bak",
};

class Handle {
public:
    explicit Handle(HANDLE value) : value_(value) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value_(std::exchange(other.value_, INVALID_HANDLE_VALUE)) {}
    ~Handle() {
        if (*this) CloseHandle(value_);
    }
    explicit operator bool() const { return value_ && value_ != INVALID_HANDLE_VALUE; }
    HANDLE get() const { return value_; }

private:
    HANDLE value_;
};

struct Move {
    fs::path source;
    fs::path destination;
    bool is_directory;
};

int CompareNames(std::wstring_view first, std::wstring_view second) {
    return CompareStringOrdinal(first.data(), static_cast<int>(first.size()),
        second.data(), static_cast<int>(second.size()), TRUE);
}

bool EqualName(std::wstring_view first, std::wstring_view second) {
    return CompareNames(first, second) == CSTR_EQUAL;
}

struct NameLess {
    bool operator()(const std::wstring& first, const std::wstring& second) const {
        return CompareNames(first, second) == CSTR_LESS_THAN;
    }
};

bool IsKept(std::wstring_view name, bool is_directory, std::wstring_view executable) {
    const auto matches = [name](std::wstring_view allowed) { return EqualName(name, allowed); };
    if (is_directory) return std::any_of(std::begin(kKeptDirectories), std::end(kKeptDirectories), matches);
    return EqualName(name, executable) || std::any_of(std::begin(kKeptFiles), std::end(kKeptFiles), matches);
}

bool IsMissing(DWORD error) {
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

[[noreturn]] void FileError(std::string_view operation, const fs::path& path, DWORD error) {
    throw std::runtime_error(std::string(operation) + " " + update::Utf8(path.native())
        + "（Windows 错误 " + std::to_string(error) + "）。");
}

DWORD Attributes(const fs::path& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        const DWORD error = GetLastError();
        if (!IsMissing(error)) FileError("无法检查目录项目", path, error);
    }
    return attributes;
}

Handle OpenArchiveDirectory(const fs::path& path, bool create) {
    if (create && !CreateDirectoryW(path.c_str(), nullptr)) {
        const DWORD error = GetLastError();
        if (error != ERROR_ALREADY_EXISTS) FileError("无法创建归档目录", path, error);
    }
    // Hold the actual node open without delete sharing so its name cannot be
    // replaced with a redirect while files are being archived.
    Handle handle(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!handle) FileError("无法打开归档目录", path, GetLastError());
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle.get(), &info)) {
        FileError("无法检查归档目录", path, GetLastError());
    }
    if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        throw std::runtime_error("归档路径必须是普通目录，不能使用链接或其他重解析点。"
            + update::Utf8(path.native()));
    }
    return handle;
}

Handle OpenManifest(const fs::path& path, bool create) {
    Handle handle(CreateFileW(path.c_str(), DELETE | (create ? GENERIC_WRITE : GENERIC_READ),
        FILE_SHARE_READ, nullptr, create ? CREATE_NEW : OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!handle) {
        const auto error = GetLastError();
        if (create && (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS)) {
            throw std::runtime_error("已有目录归档，请先恢复上一次整理。");
        }
        FileError("无法打开目录归档索引", path, error);
    }
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle.get(), &info)) {
        FileError("无法检查目录归档索引", path, GetLastError());
    }
    if ((info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        || info.nNumberOfLinks != 1) {
        throw std::runtime_error("目录归档索引必须是普通文件。");
    }
    return handle;
}

bool RetireManifest(const Handle& manifest) {
    FILE_DISPOSITION_INFO disposition{};
    disposition.DeleteFile = TRUE;
    return SetFileInformationByHandle(manifest.get(), FileDispositionInfo, &disposition, sizeof(disposition)) != 0;
}

void RequireStoppedGame(const fs::path& executable) {
    const auto name = executable.filename().native();
    const auto root = executable.parent_path();
    if (Attributes(root / L".pal4plus-update/pending.json") != INVALID_FILE_ATTRIBUTES) {
        throw std::runtime_error("请等待宿主更新完成后再整理目录。");
    }
    const Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snapshot) throw std::runtime_error("无法检查游戏进程。");

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snapshot.get(), &entry)) throw std::runtime_error("无法读取游戏进程列表。");
    do {
        if (!EqualName(entry.szExeFile, name) && !EqualName(entry.szExeFile, L"PAL4.exe")
            && !EqualName(entry.szExeFile, L"PAL4-LAA.exe") && !EqualName(entry.szExeFile, L"launch.exe")) continue;
        const Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID));
        if (!process) {
            if (GetLastError() == ERROR_INVALID_PARAMETER) continue; // The process exited after the snapshot.
            throw std::runtime_error("无法确认游戏进程是否已退出，请结束游戏后重试。");
        }
        std::wstring path(32768, L'\0');
        DWORD size = static_cast<DWORD>(path.size());
        if (!QueryFullProcessImageNameW(process.get(), 0, path.data(), &size)) {
            throw std::runtime_error("无法确认游戏进程是否已退出，请结束游戏后重试。");
        }
        path.resize(size);
        const auto process_root = fs::path(path).parent_path();
        std::error_code error;
        if (EqualName(process_root.native(), root.native()) || fs::equivalent(process_root, root, error)) {
            throw std::runtime_error("游戏仍在运行，请退出游戏后再整理或恢复目录。");
        }
    } while (Process32NextW(snapshot.get(), &entry));
    if (GetLastError() != ERROR_NO_MORE_FILES) throw std::runtime_error("无法读取游戏进程列表。");
}

fs::path VerifiedGame(const fs::path& executable) {
    std::error_code error;
    const auto absolute = fs::absolute(executable, error).lexically_normal();
    if (error || !fs::is_regular_file(absolute, error) || !mods::IdentifyGame(absolute)) {
        throw std::runtime_error("无法识别所选游戏程序，未更改游戏目录。");
    }
    const auto root = fs::canonical(absolute.parent_path(), error);
    if (error) throw std::runtime_error("无法确定所选游戏程序的目录。");
    return root / absolute.filename();
}

bool SafeLeaf(std::wstring_view name) {
    if (name.empty() || name.size() > 255 || name.back() == L' ' || name.back() == L'.'
        || name.find_first_of(L"<>:\"/\\|?*") != std::wstring_view::npos
        || std::any_of(name.begin(), name.end(), [](wchar_t value) { return value < 32; })) {
        return false;
    }
    auto stem = name.substr(0, name.find(L'.'));
    while (!stem.empty() && stem.back() == L' ') stem.remove_suffix(1);
    if (EqualName(stem, L"CON") || EqualName(stem, L"PRN") || EqualName(stem, L"AUX")
        || EqualName(stem, L"NUL") || EqualName(stem, L"CONIN$") || EqualName(stem, L"CONOUT$")) {
        return false;
    }
    return stem.size() != 4 || (!EqualName(stem.substr(0, 3), L"COM") && !EqualName(stem.substr(0, 3), L"LPT"))
        || std::wstring_view(L"123456789¹²³").find(stem.back()) == std::wstring_view::npos;
}

std::vector<Move> PlanMoves(const fs::path& executable) {
    std::vector<Move> moves;
    const auto root = executable.parent_path();
    const auto executable_name = executable.filename().native();
    std::error_code error;
    fs::directory_iterator entry(root, error);
    const fs::directory_iterator end;
    for (; !error && entry != end; entry.increment(error)) {
        const auto& path = entry->path();
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) FileError("无法检查游戏目录项目", path, GetLastError());
        const bool is_directory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        const auto name = path.filename().native();
        if (IsKept(name, is_directory, executable_name)) continue;
        if (!SafeLeaf(name) || update::Wide(update::Utf8(name)) != name) {
            throw std::runtime_error("游戏目录包含无法安全归档的名称 " + update::Utf8(name) + "。");
        }
        moves.push_back({path, {}, is_directory});
    }
    if (error) throw std::runtime_error("无法枚举游戏目录 " + update::Utf8(root.native()) + "。");
    return moves;
}

fs::path ChooseArchivePath(const fs::path& archive, const Move& move,
    std::set<std::wstring, NameLess>& reserved) {
    const auto name = move.source.filename();
    const auto extension = move.is_directory ? std::wstring() : name.extension().native();
    const auto stem = move.is_directory ? name.native() : name.stem().native();
    for (unsigned suffix = 0; suffix < 10000; ++suffix) {
        auto candidate_name = name.native();
        if (suffix != 0) {
            const auto addition = L" (" + std::to_wstring(suffix) + L")";
            const auto space = 255 - addition.size();
            const auto full_extension = extension.size() < space ? extension : std::wstring();
            auto kept = full_extension == extension ? stem.substr(0, space - full_extension.size())
                                                     : name.native().substr(0, space);
            if (!kept.empty() && kept.back() >= 0xd800 && kept.back() <= 0xdbff) kept.pop_back();
            candidate_name = kept + addition + full_extension;
            if (!SafeLeaf(candidate_name)) continue;
        }
        const auto candidate = archive / candidate_name;
        if (Attributes(candidate) == INVALID_FILE_ATTRIBUTES && reserved.insert(candidate_name).second) return candidate;
    }
    throw std::runtime_error("无法为归档项目分配未使用的名称 " + update::Utf8(move.source.native()) + "。");
}

std::string FormatManifest(const std::vector<Move>& moves) {
    auto entries = Json::array();
    for (const auto& move : moves) {
        entries.push_back({
            {"original", update::Utf8(move.source.filename().native())},
            {"archived", update::Utf8(move.destination.filename().native())},
            {"directory", move.is_directory},
        });
    }
    auto content = Json{{"schema", 1}, {"entries", std::move(entries)}}.dump(2) + '\n';
    if (content.size() > kMaxManifestBytes) throw std::runtime_error("目录归档索引过大，未移动文件。");
    return content;
}

void WriteManifest(const Handle& handle, const fs::path& path, std::string_view content) {
    const auto bytes = static_cast<DWORD>(content.size());
    DWORD written = 0;
    if (!WriteFile(handle.get(), content.data(), bytes, &written, nullptr) || !FlushFileBuffers(handle.get())) {
        FileError("无法保存目录归档索引", path, GetLastError());
    }
    if (written != bytes) throw std::runtime_error("未能完整写入目录归档索引。");
}

std::vector<Move> ReadManifest(const Handle& handle, const fs::path& path,
    const fs::path& archive, const fs::path& game) {
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(handle.get(), &size)) FileError("无法读取目录归档索引", path, GetLastError());
    if (size.QuadPart <= 0 || size.QuadPart > kMaxManifestBytes) {
        throw std::runtime_error("目录归档索引为空或过大。");
    }
    std::string content(static_cast<std::size_t>(size.QuadPart), '\0');
    DWORD read = 0;
    if (!ReadFile(handle.get(), content.data(), static_cast<DWORD>(content.size()), &read, nullptr)) {
        FileError("无法读取目录归档索引", path, GetLastError());
    }
    if (read != content.size()) throw std::runtime_error("未能完整读取目录归档索引。");
    try {
        const auto manifest = Json::parse(content);
        const auto& entries = manifest.at("entries");
        if (manifest.at("schema") != 1 || !entries.is_array() || entries.empty()) {
            throw std::runtime_error("目录归档索引的格式不受支持。");
        }
        std::set<std::wstring, NameLess> originals;
        std::set<std::wstring, NameLess> archived;
        std::vector<Move> moves;
        moves.reserve(entries.size());
        for (const auto& entry : entries) {
            const auto original = update::Wide(entry.at("original").get_ref<const std::string&>());
            const auto saved = update::Wide(entry.at("archived").get_ref<const std::string&>());
            const auto directory = entry.at("directory").get<bool>();
            if (!SafeLeaf(original) || !SafeLeaf(saved)
                || IsKept(original, directory, game.filename().native())
                || !originals.insert(original).second || !archived.insert(saved).second) {
                throw std::runtime_error("目录归档索引包含不安全或重复的名称。");
            }
            moves.push_back({archive / saved, game.parent_path() / original, directory});
        }
        return moves;
    } catch (const Json::exception&) {
        throw std::runtime_error("无法解析目录归档索引。");
    }
}

void PreflightRestore(std::vector<Move>& moves) {
    std::erase_if(moves, [](const Move& move) {
        const auto attributes = Attributes(move.source);
        const auto destination = Attributes(move.destination);
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            // Either the archive or the restore may have been interrupted.
            if (destination != INVALID_FILE_ATTRIBUTES &&
                move.is_directory == ((destination & FILE_ATTRIBUTE_DIRECTORY) != 0)) return true;
            throw std::runtime_error("缺少归档项目 " + update::Utf8(move.source.native()) + "。");
        }
        if (move.is_directory != ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)) {
            throw std::runtime_error("归档项目类型已变更 " + update::Utf8(move.source.native()) + "。");
        }
        if (destination != INVALID_FILE_ATTRIBUTES) {
            throw std::runtime_error("游戏目录已有同名项目 " + update::Utf8(move.destination.native()) + "。");
        }
        return false;
    });
}

void ApplyMoves(const std::vector<Move>& moves, const fs::path& archive,
    const Handle& manifest, const fs::path& manifest_path, bool restoring) {
    std::size_t completed = 0;
    try {
        for (const auto& move : moves) {
            // This same-volume rename also moves a reparse point as a single entry.
            if (!MoveFileExW(move.source.c_str(), move.destination.c_str(), MOVEFILE_WRITE_THROUGH)) {
                FileError(restoring ? "无法恢复" : "无法归档", move.source, GetLastError());
            }
            ++completed;
        }
        if (restoring && !RetireManifest(manifest)) {
            FileError("无法清除已恢复的目录归档索引", manifest_path, GetLastError());
        }
    } catch (const std::exception& failure) {
        std::size_t not_reverted = 0;
        while (completed != 0) {
            const auto& move = moves[--completed];
            if (!MoveFileExW(move.destination.c_str(), move.source.c_str(), MOVEFILE_WRITE_THROUGH)) {
                ++not_reverted;
            }
        }
        if (not_reverted != 0) {
            throw std::runtime_error(std::string(failure.what()) + " 有 "
                + std::to_string(not_reverted) + " 项未能回滚。请检查游戏目录和 "
                + update::Utf8(archive.native()) + "。");
        }
        if (!restoring && !RetireManifest(manifest)) {
            FileError("已移回文件，但无法清除目录归档索引", manifest_path, GetLastError());
        }
        throw;
    }
}

}  // namespace

std::size_t TidyGameDirectory(const fs::path& executable) {
    const auto game = VerifiedGame(executable);
    RequireStoppedGame(game);
    auto moves = PlanMoves(game);
    if (moves.empty()) return 0;

    const auto mods_dir = game.parent_path() / L"mods";
    const auto mods_handle = OpenArchiveDirectory(mods_dir, true);
    const auto archive_dir = mods_dir / L"rootelse";
    const auto archive_handle = OpenArchiveDirectory(archive_dir, true);
    std::set<std::wstring, NameLess> reserved;
    std::set<std::wstring, NameLess> originals;
    for (auto& move : moves) {
        if (!originals.insert(move.source.filename().native()).second) {
            throw std::runtime_error("游戏目录存在仅大小写不同的归档项目，无法安全恢复。");
        }
        move.destination = ChooseArchivePath(archive_dir, move, reserved);
    }
    const auto manifest_path = mods_dir / kManifestName;
    const auto content = FormatManifest(moves);
    RequireStoppedGame(game);
    const auto manifest = OpenManifest(manifest_path, true);
    try {
        WriteManifest(manifest, manifest_path, content);
    } catch (...) {
        RetireManifest(manifest);
        throw;
    }
    ApplyMoves(moves, archive_dir, manifest, manifest_path, false);
    return moves.size();
}

bool HasGameDirectoryBackup(const fs::path& executable) {
    if (executable.empty()) return false;
    const auto mods_dir = executable.parent_path() / L"mods";
    const DWORD mods_attributes = GetFileAttributesW(mods_dir.c_str());
    if (mods_attributes == INVALID_FILE_ATTRIBUTES || !(mods_attributes & FILE_ATTRIBUTE_DIRECTORY)
        || (mods_attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    const DWORD marker_attributes = GetFileAttributesW((mods_dir / kManifestName).c_str());
    return marker_attributes != INVALID_FILE_ATTRIBUTES
        && !(marker_attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}

std::size_t RestoreGameDirectory(const fs::path& executable) {
    return RestoreSetupArchive(VerifiedGame(executable).parent_path());
}

std::size_t RestoreSetupArchive(const fs::path& root) {
    const auto game = root / L"PAL4.exe";
    RequireStoppedGame(game);
    const auto mods_dir = game.parent_path() / L"mods";
    const auto mods_handle = OpenArchiveDirectory(mods_dir, false);
    const auto archive_dir = mods_dir / L"rootelse";
    const auto archive_handle = OpenArchiveDirectory(archive_dir, false);
    const auto manifest_path = mods_dir / kManifestName;
    const auto manifest = OpenManifest(manifest_path, false);
    auto moves = ReadManifest(manifest, manifest_path, archive_dir, game);
    PreflightRestore(moves);
    RequireStoppedGame(game);
    ApplyMoves(moves, archive_dir, manifest, manifest_path, true);
    return moves.size();
}

}  // namespace pal4::inject::launcher
