#include "pal4inject/mod_runtime_check.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <tuple>
#include <cstdint>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winver.h>

namespace pal4::inject {
namespace {

namespace fs = std::filesystem;

constexpr std::uint64_t kMaxPeFileBytes = 256ull * 1024ull * 1024ull;
constexpr std::size_t kMaxImportDescriptors = 1024;
constexpr std::size_t kMaxImportThunks = 8192;
constexpr std::size_t kMaxDllNameLength = 256;

bool ReadU16(const std::vector<std::uint8_t>& bytes, const std::size_t offset,
             std::uint16_t* value) {
    if (offset > bytes.size() || bytes.size() - offset < 2) return false;
    *value = static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(bytes[offset]) |
        (static_cast<std::uint16_t>(bytes[offset + 1]) << 8));
    return true;
}

bool ReadU32(const std::vector<std::uint8_t>& bytes, const std::size_t offset,
             std::uint32_t* value) {
    if (offset > bytes.size() || bytes.size() - offset < 4) return false;
    *value = static_cast<std::uint32_t>(bytes[offset]) |
             (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
             (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
             (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
    return true;
}

bool ReadU64(const std::vector<std::uint8_t>& bytes, const std::size_t offset,
             std::uint64_t* value) {
    if (offset > bytes.size() || bytes.size() - offset < 8) return false;
    std::uint64_t low = 0;
    std::uint64_t high = 0;
    ReadU32(bytes, offset, reinterpret_cast<std::uint32_t*>(&low));
    ReadU32(bytes, offset + 4, reinterpret_cast<std::uint32_t*>(&high));
    *value = low | (high << 32);
    return true;
}

std::string ToLowerAscii(std::string text) {
    for (char& ch : text) {
        const unsigned char byte = static_cast<unsigned char>(ch);
        if (byte >= 'A' && byte <= 'Z') {
            ch = static_cast<char>(byte - 'A' + 'a');
        }
    }
    return text;
}

bool ReadFileBytes(const fs::path& path, std::vector<std::uint8_t>* bytes, std::string* error) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        if (error) *error = "open_failed";
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 ||
        static_cast<std::uint64_t>(size.QuadPart) > kMaxPeFileBytes) {
        CloseHandle(file);
        if (error) *error = "invalid_size";
        return false;
    }
    bytes->assign(static_cast<std::size_t>(size.QuadPart), 0);
    std::size_t total = 0;
    while (total < bytes->size()) {
        const std::size_t remaining = bytes->size() - total;
        const DWORD chunk = static_cast<DWORD>((std::min)(remaining, std::size_t{1u << 24}));
        DWORD read = 0;
        if (!ReadFile(file, bytes->data() + total, chunk, &read, nullptr) || read == 0) {
            CloseHandle(file);
            if (error) *error = "read_failed";
            return false;
        }
        total += read;
    }
    CloseHandle(file);
    return true;
}

struct PeSection {
    std::uint32_t virtual_address = 0;
    std::uint32_t virtual_size = 0;
    std::uint32_t raw_size = 0;
    std::uint32_t raw_pointer = 0;
};

bool MapRvaToOffset(const std::vector<std::uint8_t>& bytes, const std::vector<PeSection>& sections,
                    const std::uint32_t rva, std::size_t* offset) {
    for (const auto& section : sections) {
        if (rva < section.virtual_address) continue;
        const std::uint32_t delta = rva - section.virtual_address;
        const std::uint32_t span = (std::max)(section.virtual_size, section.raw_size);
        if (delta >= span) continue;
        if (delta >= section.raw_size) return false;
        const std::uint64_t file_offset =
            static_cast<std::uint64_t>(section.raw_pointer) + delta;
        if (file_offset >= bytes.size()) return false;
        *offset = static_cast<std::size_t>(file_offset);
        return true;
    }
    return false;
}

bool ReadCStringAtRva(const std::vector<std::uint8_t>& bytes,
                      const std::vector<PeSection>& sections, const std::uint32_t rva,
                      const std::size_t max_length, std::string* text, std::string* error) {
    std::size_t offset = 0;
    if (!MapRvaToOffset(bytes, sections, rva, &offset)) {
        if (error) *error = "rva_unmapped";
        return false;
    }
    text->clear();
    for (std::size_t index = 0; index < max_length && offset + index < bytes.size(); ++index) {
        const char ch = static_cast<char>(bytes[offset + index]);
        if (ch == '\0') return true;
        text->push_back(ch);
    }
    if (error) *error = "string_unterminated";
    return false;
}

bool ReadImportThunks(const std::vector<std::uint8_t>& bytes,
                      const std::vector<PeSection>& sections, const bool pe32_plus,
                      const std::uint32_t thunk_rva, std::set<std::string>* symbols,
                      std::string* error) {
    const std::size_t entry_size = pe32_plus ? 8 : 4;
    for (std::size_t index = 0; index < kMaxImportThunks; ++index) {
        const std::uint64_t offset_delta = static_cast<std::uint64_t>(index) * entry_size;
        if (static_cast<std::uint64_t>(thunk_rva) + offset_delta > 0xFFFFFFFFull) return true;
        const std::uint32_t entry_rva =
            static_cast<std::uint32_t>(static_cast<std::uint64_t>(thunk_rva) + offset_delta);
        std::size_t entry_offset = 0;
        if (!MapRvaToOffset(bytes, sections, entry_rva, &entry_offset)) {
            if (error) *error = "thunk_unmapped";
            return false;
        }
        std::uint64_t value = 0;
        if (pe32_plus) {
            if (entry_offset > bytes.size() || bytes.size() - entry_offset < 8) {
                if (error) *error = "thunk_truncated";
                return false;
            }
            ReadU64(bytes, entry_offset, &value);
            if (value == 0) return true;
            if ((value & 0x8000000000000000ull) != 0) continue;
            if (value > 0xFFFFFFFFull) {
                if (error) *error = "thunk_rva_overflow";
                return false;
            }
            std::string name;
            if (!ReadCStringAtRva(bytes, sections, static_cast<std::uint32_t>(value) + 2,
                                  kMaxDllNameLength, &name, error)) {
                return false;
            }
            symbols->insert(std::move(name));
        } else {
            std::uint32_t value32 = 0;
            if (!ReadU32(bytes, entry_offset, &value32)) {
                if (error) *error = "thunk_truncated";
                return false;
            }
            if (value32 == 0) return true;
            if ((value32 & 0x80000000u) != 0) continue;
            std::string name;
            if (!ReadCStringAtRva(bytes, sections, value32 + 2, kMaxDllNameLength, &name, error)) {
                return false;
            }
            symbols->insert(std::move(name));
        }
    }
    return true;
}

std::wstring SystemDirectoryForProcess() {
    wchar_t buffer[MAX_PATH]{};
    const UINT wow64 = GetSystemWow64DirectoryW(buffer, MAX_PATH);
    if (wow64 > 0 && wow64 < MAX_PATH) {
        return std::wstring(buffer, wow64);
    }
    const UINT system = GetSystemDirectoryW(buffer, MAX_PATH);
    if (system > 0 && system < MAX_PATH) {
        return std::wstring(buffer, system);
    }
    return {};
}

bool ReadFileVersion(const fs::path& path, std::uint32_t* major, std::uint32_t* minor,
                     std::uint32_t* build, std::uint32_t* revision, std::string* text) {
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), nullptr);
    if (!size) return false;
    std::vector<std::uint8_t> buffer(size, 0);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, buffer.data())) return false;
    void* fixed_info = nullptr;
    UINT fixed_size = 0;
    if (!VerQueryValueW(buffer.data(), L"\\", &fixed_info, &fixed_size) || !fixed_info ||
        fixed_size < sizeof(VS_FIXEDFILEINFO)) {
        return false;
    }
    const auto* info = static_cast<const VS_FIXEDFILEINFO*>(fixed_info);
    if (info->dwSignature != 0xFEEF04BDu) return false;
    *major = HIWORD(info->dwFileVersionMS);
    *minor = LOWORD(info->dwFileVersionMS);
    *build = HIWORD(info->dwFileVersionLS);
    *revision = LOWORD(info->dwFileVersionLS);
    *text = std::to_string(*major) + "." + std::to_string(*minor) + "." +
            std::to_string(*build) + "." + std::to_string(*revision);
    return true;
}

Msvcp140Runtime QueryMsvcp140RuntimeUncached() {
    Msvcp140Runtime result;
    const auto directory = SystemDirectoryForProcess();
    if (directory.empty()) return result;
    const fs::path file(directory + L"\\msvcp140.dll");
    result.path = PathToUtf8(file);
    std::error_code ec;
    if (!fs::is_regular_file(file, ec) || ec) {
        return result;
    }
    result.found = true;
    result.version_read =
        ReadFileVersion(file, &result.major, &result.minor, &result.build, &result.revision,
                        &result.version);
    result.supports_dynamic_crt =
        result.version_read &&
        MeetsConstexprMutexRuntimeVersion(result.major, result.minor, result.build,
                                          result.revision);
    return result;
}

}  // namespace

bool MeetsConstexprMutexRuntimeVersion(const std::uint32_t major, const std::uint32_t minor,
                                       const std::uint32_t build,
                                       const std::uint32_t revision) noexcept {
    return std::make_tuple(major, minor, build, revision) >=
           std::make_tuple(kConstexprMutexMsvcp140Major, kConstexprMutexMsvcp140Minor,
                           kConstexprMutexMsvcp140Build, 0u);
}

Msvcp140Runtime QueryMsvcp140Runtime() {
    static const Msvcp140Runtime cached = QueryMsvcp140RuntimeUncached();
    return cached;
}

std::string PathToUtf8(const fs::path& path) {
    const auto wide = path.wstring();
    if (wide.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string text(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), text.data(), size,
                        nullptr, nullptr);
    return text;
}

NativeDllImports InspectNativeDllImports(const fs::path& path) {
    NativeDllImports result;
    std::vector<std::uint8_t> bytes;
    std::string error;
    if (!ReadFileBytes(path, &bytes, &error)) return result;

    std::uint16_t dos_magic = 0;
    if (!ReadU16(bytes, 0, &dos_magic) || dos_magic != 0x5A4Du) return result;
    std::uint32_t pe_offset = 0;
    if (!ReadU32(bytes, 0x3C, &pe_offset) || pe_offset > bytes.size() ||
        bytes.size() - pe_offset < 24) {
        return result;
    }
    std::uint32_t signature = 0;
    if (!ReadU32(bytes, pe_offset, &signature) || signature != 0x00004550u) return result;

    const std::size_t file_header = static_cast<std::size_t>(pe_offset) + 4;
    std::uint16_t section_count = 0;
    std::uint16_t optional_size = 0;
    if (!ReadU16(bytes, file_header + 2, &section_count) ||
        !ReadU16(bytes, file_header + 16, &optional_size)) {
        return result;
    }
    const std::size_t optional = file_header + 20;
    if (optional > bytes.size() || bytes.size() - optional < 2) return result;
    std::uint16_t magic = 0;
    ReadU16(bytes, optional, &magic);
    bool pe32_plus = false;
    std::size_t data_directory_offset = 0;
    std::size_t number_of_rva_offset = 0;
    if (magic == 0x10Bu) {
        pe32_plus = false;
        data_directory_offset = optional + 96;
        number_of_rva_offset = optional + 92;
    } else if (magic == 0x20Bu) {
        pe32_plus = true;
        data_directory_offset = optional + 112;
        number_of_rva_offset = optional + 108;
    } else {
        return result;
    }
    if (optional + optional_size > bytes.size() || optional_size < data_directory_offset + 16 - optional) {
        return result;
    }
    std::uint32_t rva_count = 0;
    if (!ReadU32(bytes, number_of_rva_offset, &rva_count) || rva_count < 2) {
        // Valid PE without an import directory: nothing to check.
        result.valid = true;
        return result;
    }

    const std::size_t section_table =
        optional + static_cast<std::size_t>(optional_size);
    std::vector<PeSection> sections;
    sections.reserve(section_count);
    for (std::size_t index = 0; index < section_count; ++index) {
        const std::size_t entry = section_table + index * 40;
        if (entry > bytes.size() || bytes.size() - entry < 40) return result;
        PeSection section;
        ReadU32(bytes, entry + 8, &section.virtual_size);
        ReadU32(bytes, entry + 12, &section.virtual_address);
        ReadU32(bytes, entry + 16, &section.raw_size);
        ReadU32(bytes, entry + 20, &section.raw_pointer);
        sections.push_back(section);
    }

    std::uint32_t import_rva = 0;
    std::uint32_t import_size = 0;
    ReadU32(bytes, data_directory_offset + 8, &import_rva);
    ReadU32(bytes, data_directory_offset + 12, &import_size);
    if (import_rva == 0) {
        result.valid = true;
        return result;
    }

    for (std::size_t index = 0; index < kMaxImportDescriptors; ++index) {
        const std::uint64_t delta = static_cast<std::uint64_t>(index) * 20;
        if (static_cast<std::uint64_t>(import_rva) + delta > 0xFFFFFFFFull) break;
        const std::uint32_t descriptor_rva =
            static_cast<std::uint32_t>(static_cast<std::uint64_t>(import_rva) + delta);
        std::size_t descriptor_offset = 0;
        if (!MapRvaToOffset(bytes, sections, descriptor_rva, &descriptor_offset)) {
            result.valid = false;
            result.imports_msvcp140 = false;
            result.imports_vcruntime140 = false;
            result.imports_constexpr_mutex = false;
            result.msvcp140_symbols.clear();
            return result;
        }
        std::uint32_t original_first_thunk = 0;
        std::uint32_t name_rva = 0;
        std::uint32_t first_thunk = 0;
        ReadU32(bytes, descriptor_offset + 0, &original_first_thunk);
        ReadU32(bytes, descriptor_offset + 12, &name_rva);
        ReadU32(bytes, descriptor_offset + 16, &first_thunk);
        if (name_rva == 0) break;

        std::string dll_name;
        if (!ReadCStringAtRva(bytes, sections, name_rva, kMaxDllNameLength, &dll_name, &error)) {
            result.valid = false;
            return result;
        }
        const std::string lower_name = ToLowerAscii(dll_name);
        const std::uint32_t thunk_rva =
            original_first_thunk ? original_first_thunk : first_thunk;
        if (lower_name == "msvcp140.dll") {
            result.imports_msvcp140 = true;
            if (thunk_rva != 0 &&
                !ReadImportThunks(bytes, sections, pe32_plus, thunk_rva,
                                  &result.msvcp140_symbols, &error)) {
                return result;
            }
        } else if (lower_name == "vcruntime140.dll" || lower_name == "vcruntime140_1.dll") {
            result.imports_vcruntime140 = true;
        }
    }

    result.imports_constexpr_mutex =
        result.imports_msvcp140 &&
        result.msvcp140_symbols.find("_Mtx_lock") != result.msvcp140_symbols.end() &&
        result.msvcp140_symbols.find("_Mtx_init_in_situ") == result.msvcp140_symbols.end();
    result.valid = true;
    return result;
}

NativeDllRuntimeRisk EvaluateNativeDllRuntime(const fs::path& path) {
    NativeDllRuntimeRisk risk;
    const auto imports = InspectNativeDllImports(path);
    if (!imports.valid) return risk;
    risk.inspected = true;
    risk.imports_dynamic_crt = imports.imports_msvcp140 || imports.imports_vcruntime140;
    risk.imports_constexpr_mutex = imports.imports_constexpr_mutex;
    if (!risk.imports_dynamic_crt) return risk;
    risk.runtime = QueryMsvcp140Runtime();
    risk.unsafe = !risk.runtime.supports_dynamic_crt;
    return risk;
}

}  // namespace pal4::inject
