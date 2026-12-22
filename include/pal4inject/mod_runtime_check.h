#pragma once

#include <cstdint>
#include <filesystem>
#include <set>
#include <string>

namespace pal4::inject {

// MSVC 14.40 (VS 2022 17.10) made std::mutex constructors constexpr. A DLL built with
// those headers zero-initializes static mutexes and calls _Mtx_lock directly, which
// crashes inside an older msvcp140.dll that still expects the runtime constructor.
// The minimum msvcp140.dll file version that understands the constexpr layout is
// 14.40.33807.0.
inline constexpr std::uint32_t kConstexprMutexMsvcp140Major = 14;
inline constexpr std::uint32_t kConstexprMutexMsvcp140Minor = 40;
inline constexpr std::uint32_t kConstexprMutexMsvcp140Build = 33807;

bool MeetsConstexprMutexRuntimeVersion(std::uint32_t major, std::uint32_t minor,
                                       std::uint32_t build, std::uint32_t revision) noexcept;

struct Msvcp140Runtime {
    bool found = false;   // msvcp140.dll exists at the queried path
    bool version_read = false;
    std::string path;     // UTF-8 path that was queried
    std::string version;  // "14.51.36247.0"; empty if unavailable
    std::uint32_t major = 0;
    std::uint32_t minor = 0;
    std::uint32_t build = 0;
    std::uint32_t revision = 0;
    bool supports_dynamic_crt = false;  // version >= 14.40.33807.0
};

// Version of the x86 msvcp140.dll that a 32-bit process loads: SysWOW64 on 64-bit
// Windows, System32 on 32-bit Windows. The result is cached after the first call.
Msvcp140Runtime QueryMsvcp140Runtime();

struct NativeDllImports {
    bool valid = false;  // PE32/PE32+ headers and import directory parsed
    bool imports_msvcp140 = false;
    bool imports_vcruntime140 = false;
    bool imports_constexpr_mutex = false;  // imports _Mtx_lock without _Mtx_init_in_situ
    std::set<std::string> msvcp140_symbols;
};

// Reads the import table of a PE image on disk. Never loads the image.
NativeDllImports InspectNativeDllImports(const std::filesystem::path& path);

struct NativeDllRuntimeRisk {
    bool inspected = false;
    bool unsafe = false;  // dynamic CRT import while the loaded runtime is older than 14.40
    bool imports_dynamic_crt = false;
    bool imports_constexpr_mutex = false;
    Msvcp140Runtime runtime;
};

NativeDllRuntimeRisk EvaluateNativeDllRuntime(const std::filesystem::path& path);

// UTF-8 conversion for log lines.
std::string PathToUtf8(const std::filesystem::path& path);

}  // namespace pal4::inject
