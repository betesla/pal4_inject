#include "pal4inject/dpi_override.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cwchar>
#include <system_error>
#include <vector>

namespace pal4::inject {
namespace {

namespace fs = std::filesystem;

constexpr wchar_t kLayersKey[] =
    L"Software\\Microsoft\\Windows NT\\CurrentVersion\\AppCompatFlags\\Layers";

std::wstring WindowsError(const wchar_t* action, const LSTATUS status) {
    wchar_t* buffer = nullptr;
    const auto size = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, static_cast<DWORD>(status), 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    std::wstring detail;
    if (size && buffer) {
        detail.assign(buffer, size);
        LocalFree(buffer);
    }
    while (!detail.empty() && (detail.back() == L'\r' || detail.back() == L'\n' || detail.back() == L' '))
        detail.pop_back();
    std::wstring message = std::wstring(action) + L"（Windows 错误 " + std::to_wstring(status) + L"）";
    if (!detail.empty()) message += L"：" + detail;
    return message;
}

std::vector<std::wstring> SplitTokens(const std::wstring_view text) {
    std::vector<std::wstring> tokens;
    std::size_t index = 0;
    while (index < text.size()) {
        while (index < text.size() && (text[index] == L' ' || text[index] == L'\t')) ++index;
        const auto start = index;
        while (index < text.size() && text[index] != L' ' && text[index] != L'\t') ++index;
        if (index > start) tokens.emplace_back(text.substr(start, index - start));
    }
    return tokens;
}

bool ReadLayerValue(const std::wstring& name, std::wstring* value, bool* exists, std::wstring* error) {
    *exists = false;
    value->clear();
    HKEY key = nullptr;
    LSTATUS status = RegOpenKeyExW(HKEY_CURRENT_USER, kLayersKey, 0, KEY_READ, &key);
    if (status == ERROR_FILE_NOT_FOUND) return true;
    if (status != ERROR_SUCCESS) {
        if (error) *error = WindowsError(L"无法读取游戏的 DPI 兼容设置", status);
        return false;
    }
    DWORD type = 0;
    DWORD bytes = 0;
    status = RegQueryValueExW(key, name.c_str(), nullptr, &type, nullptr, &bytes);
    if (status == ERROR_FILE_NOT_FOUND) {
        RegCloseKey(key);
        return true;
    }
    if (status != ERROR_SUCCESS) {
        RegCloseKey(key);
        if (error) *error = WindowsError(L"无法读取游戏的 DPI 兼容设置", status);
        return false;
    }
    if (type != REG_SZ && type != REG_EXPAND_SZ) {
        RegCloseKey(key);
        return true;
    }
    std::wstring data(bytes / sizeof(wchar_t) + 1, L'\0');
    DWORD capacity = static_cast<DWORD>(data.size() * sizeof(wchar_t));
    status = RegQueryValueExW(key, name.c_str(), nullptr, &type,
        reinterpret_cast<LPBYTE>(data.data()), &capacity);
    RegCloseKey(key);
    if (status != ERROR_SUCCESS) {
        if (error) *error = WindowsError(L"无法读取游戏的 DPI 兼容设置", status);
        return false;
    }
    data.resize(capacity / sizeof(wchar_t));
    while (!data.empty() && data.back() == L'\0') data.pop_back();
    *value = std::move(data);
    *exists = true;
    return true;
}

bool WriteLayerValue(const std::wstring& name, const std::wstring& value, std::wstring* error) {
    HKEY key = nullptr;
    LSTATUS status = RegCreateKeyExW(HKEY_CURRENT_USER, kLayersKey, 0, nullptr, 0, KEY_SET_VALUE,
        nullptr, &key, nullptr);
    if (status != ERROR_SUCCESS) {
        if (error) *error = WindowsError(L"无法写入游戏的 DPI 兼容设置", status);
        return false;
    }
    if (value.empty()) {
        status = RegDeleteValueW(key, name.c_str());
        if (status == ERROR_FILE_NOT_FOUND) status = ERROR_SUCCESS;
    } else {
        status = RegSetValueExW(key, name.c_str(), 0, REG_SZ,
            reinterpret_cast<const BYTE*>(value.c_str()),
            static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    }
    RegCloseKey(key);
    if (status != ERROR_SUCCESS) {
        if (error) *error = WindowsError(L"无法写入游戏的 DPI 兼容设置", status);
        return false;
    }
    return true;
}

std::wstring NormalizePath(const fs::path& path) {
    std::error_code ec;
    auto absolute = fs::absolute(path, ec);
    if (ec) absolute = path;
    return absolute.lexically_normal().wstring();
}

bool SamePath(const std::wstring& left, const std::wstring& right) {
    return _wcsicmp(left.c_str(), right.c_str()) == 0;
}

}  // namespace

std::wstring UpdateDpiAwarenessLayer(const std::wstring_view existing, const bool enabled) {
    auto tokens = SplitTokens(existing);
    const auto is_flag = [](const std::wstring& token) {
        return _wcsicmp(token.c_str(), kDpiAwareLayer) == 0;
    };
    const bool has_flag = std::any_of(tokens.begin(), tokens.end(), is_flag);
    if (enabled) {
        if (has_flag) return std::wstring(existing);
        if (tokens.empty()) return std::wstring(L"~ ") + kDpiAwareLayer;
        tokens.emplace_back(kDpiAwareLayer);
    } else {
        if (!has_flag) return std::wstring(existing);
        std::erase_if(tokens, is_flag);
        if (tokens.empty() || (tokens.size() == 1 && tokens.front() == L"~")) return {};
    }
    std::wstring result;
    for (const auto& token : tokens) {
        if (!result.empty()) result.push_back(L' ');
        result += token;
    }
    return result;
}

bool SetExecutableDpiAwareness(const fs::path& executable, const bool enabled, std::wstring* error) {
    if (error) error->clear();
    if (executable.empty()) return true;
    const auto name = NormalizePath(executable);
    std::wstring existing;
    bool exists = false;
    if (!ReadLayerValue(name, &existing, &exists, error)) return false;
    const auto updated = UpdateDpiAwarenessLayer(existing, enabled);
    if (exists && updated == existing) return true;
    if (!exists && updated.empty()) return true;
    return WriteLayerValue(name, updated, error);
}

bool SetGameDpiAwareness(const fs::path& executable, const bool enabled, std::wstring* error) {
    if (error) error->clear();
    if (executable.empty()) return true;
    std::vector<std::wstring> targets;
    const auto add = [&](const fs::path& path) {
        if (path.empty()) return;
        auto name = NormalizePath(path);
        for (const auto& existing : targets)
            if (SamePath(existing, name)) return;
        targets.push_back(std::move(name));
    };
    add(executable);
    const auto parent = executable.parent_path();
    if (!parent.empty()) {
        std::error_code ec;
        for (const auto* sibling : {L"PAL4.exe", L"PAL4-LAA.exe"}) {
            const auto path = parent / sibling;
            if (fs::is_regular_file(path, ec)) add(path);
        }
    }
    for (const auto& target : targets) {
        if (!SetExecutableDpiAwareness(fs::path(target), enabled, error)) return false;
    }
    return true;
}

}  // namespace pal4::inject
