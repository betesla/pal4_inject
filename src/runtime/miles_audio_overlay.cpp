#include "miles_audio_overlay.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "hook_logging.h"
#include "loose_file_load_log.h"
#include "media_observation_hooks.h"
#include "mod_session.h"
#include "pal4inject/loose_file_overlay.h"
#include "runtime_state.h"

namespace pal4::inject {
namespace {

// 配音与音乐由 Mss32.dll（Miles Sound System）自己读盘，绕开资源管理器，
// 所以内容 MOD 的 gamedata/PALSound/*.mp3 默认永远不会被读到。
// 这里只在 Miles 的三个「以文件名为参数」的导出上做 IAT 重定向：
//   AIL_file_read       读整段音频进内存（对白语音走这条）
//   AIL_file_size       探测文件是否存在/多大（不一起改会和 file_read 打架）
//   AIL_open_stream     流式打开（BGM 走这条）
// AIL_set_sample_file / AIL_set_3D_sample_file 收的是内存镜像而不是路径，不能也不该动。
using AilFileReadFn = void* (__stdcall*)(const char*, void*);
using AilFileSizeFn = std::int32_t (__stdcall*)(const char*);
using AilOpenStreamFn = void* (__stdcall*)(void*, const char*, std::int32_t);

constexpr const char* kMilesModule = "mss32.dll";
constexpr const char* kFileReadSymbol = "_AIL_file_read@8";
constexpr const char* kFileSizeSymbol = "_AIL_file_size@4";
constexpr const char* kOpenStreamSymbol = "_AIL_open_stream@12";

AilFileReadFn g_original_file_read = nullptr;
AilFileSizeFn g_original_file_size = nullptr;
AilOpenStreamFn g_original_open_stream = nullptr;
std::mutex g_install_mutex;
bool g_installed = false;

bool EqualsAsciiCaseInsensitive(const std::string_view lhs, const std::string_view rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        const auto left = static_cast<unsigned char>(lhs[i]);
        const auto right = static_cast<unsigned char>(rhs[i]);
        if (std::tolower(left) != std::tolower(right)) {
            return false;
        }
    }
    return true;
}

std::string LowerAscii(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](const unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return text;
}

std::filesystem::path MainExecutableDirectory() {
    static const std::filesystem::path directory = [] {
        std::wstring buffer(32768, L'\0');
        const DWORD length = GetModuleFileNameW(
            nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0 || length >= buffer.size()) {
            return std::filesystem::current_path();
        }
        buffer.resize(length);
        return std::filesystem::path(buffer).parent_path();
    }();
    return directory;
}

std::string MainExecutableDirectoryAnsi() {
    static const std::string ansi = [] {
        const auto wide = MainExecutableDirectory().wstring();
        if (wide.empty()) {
            return std::string{};
        }
        const int count = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS,
            wide.c_str(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
        if (count <= 0) {
            return std::string{};
        }
        std::string result(static_cast<std::size_t>(count), '\0');
        if (!WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, wide.c_str(),
                static_cast<int>(wide.size()), result.data(), count, nullptr, nullptr)) {
            return std::string{};
        }
        return result;
    }();
    return ansi;
}

// 游戏一般传 "gamedata\PALSound\40002.mp3" 这种相对路径；绝对路径也接受，
// 但必须先剥掉游戏目录，否则 NormalizeLooseResourcePath 会按「带盘符」直接拒绝。
std::string_view StripGameRoot(const std::string_view request) {
    const auto root = MainExecutableDirectoryAnsi();
    if (root.empty() || request.size() <= root.size()) {
        return request;
    }
    if (!EqualsAsciiCaseInsensitive(request.substr(0, root.size()), root)) {
        return request;
    }
    auto relative = request.substr(root.size());
    while (!relative.empty() && (relative.front() == '\\' || relative.front() == '/')) {
        relative.remove_prefix(1);
    }
    return relative;
}

void AppendAudioLogEntry(
    const std::string_view event,
    const std::string& resource,
    const std::filesystem::path* const file,
    const std::string_view reason,
    const std::string_view seam,
    const std::uint64_t size,
    const bool has_size) {
    std::string reason_text(reason);
    reason_text += '@';
    reason_text += seam;
    LooseFileLoadLogEntry entry{};
    entry.event = event;
    entry.loader = "miles";
    entry.mode = HookMode::replace_with_fallback;
    entry.resource_path = resource;
    if (file) {
        entry.file_path = *file;
    }
    entry.reason = reason_text;
    entry.size = size;
    entry.has_size = has_size;
    entry.fallback_result_known = true;
    entry.fallback_source = "game_file";
    entry.fallback_used = event != "override";
    entry.fallback_opened = event != "override";
    AppendLooseFileLoadLog(MainExecutableDirectory(), entry);
}

// 返回本次调用真正要交给 Miles 的路径：命中 MOD 就用 MOD 的绝对路径，
// 否则原样返回调用方给的那个指针（不做任何拷贝或改写）。
const char* EffectiveAudioPath(
    const char* const requested,
    std::string* const storage,
    const char* const seam) {
    if (!requested || !storage || !IsModSession()) {
        return requested;
    }
    auto& state = GetRuntimeState();
    // 和松散文件覆盖共用同一个开关：MOD 覆盖游戏文件生效时，音频也一并生效。
    if (!IsLooseFileOverlayActiveMode(state.GetHookMode(HookId::loose_file_overlay))) {
        return requested;
    }
    const std::string_view text(requested);
    if (text.empty() || text.size() > 512) {
        return requested;
    }
    const auto relative = NormalizeLooseResourcePath(StripGameRoot(text));
    if (!relative) {
        return requested;
    }
    const auto extension = LowerAscii(relative->extension().string());
    if (extension != ".mp3" && extension != ".wav") {
        return requested;
    }
    const auto candidate = ResolveModResource(relative->generic_string(), false);
    if (!candidate) {
        return requested;
    }

    const auto resource = relative->generic_string();
    std::error_code stat_error;
    const auto file_size = std::filesystem::file_size(*candidate, stat_error);
    if (stat_error) {
        AppendAudioLogEntry("audio_fallback", resource, &*candidate, "mod_file_missing", seam, 0, false);
        return requested;
    }
    const auto ansi = MediaAnsiPath(*candidate);
    if (ansi.empty()) {
        AppendAudioLogEntry("audio_fallback", resource, &*candidate, "unrepresentable_path", seam,
            static_cast<std::uint64_t>(file_size), true);
        return requested;
    }
    *storage = ansi;
    AppendAudioLogEntry("override", resource, &*candidate, "mod_audio_file", seam,
        static_cast<std::uint64_t>(file_size), true);
    return storage->c_str();
}

// 这个钩子挂在游戏的调用栈上，中间没有任何 C++ 异常处理。EffectiveAudioPath 会用到
// std::filesystem（path 构造、generic_string、file_size）和编码转换，任何一处抛异常
// 都会穿回游戏代码 —— 那条路径上没人接。所以这里一律兜住，失败就退回原路径：
// 结果是「这条配音没覆盖」，而不是「进程死掉」。
const char* SafeEffectiveAudioPath(
    const char* const requested,
    std::string* const storage,
    const char* const seam) noexcept {
    try {
        return EffectiveAudioPath(requested, storage, seam);
    } catch (...) {
        return requested;
    }
}

void* __stdcall Hook_AilFileRead(const char* const filename, void* const destination) {
    if (!g_original_file_read) {
        return nullptr;
    }
    std::string storage;
    return g_original_file_read(
        SafeEffectiveAudioPath(filename, &storage, "ail_file_read"), destination);
}

std::int32_t __stdcall Hook_AilFileSize(const char* const filename) {
    if (!g_original_file_size) {
        return 0;
    }
    std::string storage;
    return g_original_file_size(SafeEffectiveAudioPath(filename, &storage, "ail_file_size"));
}

void* __stdcall Hook_AilOpenStream(
    void* const driver,
    const char* const filename,
    const std::int32_t stream_memory) {
    if (!g_original_open_stream) {
        return nullptr;
    }
    std::string storage;
    return g_original_open_stream(
        driver, SafeEffectiveAudioPath(filename, &storage, "ail_open_stream"), stream_memory);
}

struct ImportBinding {
    const char* symbol = nullptr;
    void* replacement = nullptr;
    void** original = nullptr;
};

struct SlotPatch {
    void** slot = nullptr;
    void* original = nullptr;
    void* replacement = nullptr;
    void** original_pointer = nullptr;
};

struct PatchOutcome {
    int patched = 0;
    bool unresolved = false;
    // 同一进程里可能同时载入 runtime.dll 与 modhost.dll，两边都会走到 bootstrap。
    // 后到的那一个看到 IAT 已指向别的模块，必须让位，不能再串一跳。
    bool already_overlaid = false;
    std::string error;
};

// 重试跨越多个 attempt，记录必须也是全局的，否则最后一次 attempt 会忘掉先前写过的槽位。
std::array<SlotPatch, 3> g_applied_slots{};
int g_applied_slot_count = 0;

void RecordSlotPatch(const SlotPatch& patch) {
    for (int index = 0; index < g_applied_slot_count; ++index) {
        if (g_applied_slots[static_cast<std::size_t>(index)].slot == patch.slot) {
            return;
        }
    }
    if (g_applied_slot_count < static_cast<int>(g_applied_slots.size())) {
        g_applied_slots[static_cast<std::size_t>(g_applied_slot_count)] = patch;
        ++g_applied_slot_count;
    }
}

// 安装中止时必须把已经写入的槽位复原：只换 read 不换 size 会让内容和长度错配。
// 若别的宿主已改写了同一个槽位，就不覆盖它的新值。
bool RestorePatchedImports() {
    bool restored = true;
    for (int index = g_applied_slot_count - 1; index >= 0; --index) {
        const SlotPatch& patch = g_applied_slots[static_cast<std::size_t>(index)];
        void* current = *reinterpret_cast<void**>(patch.slot);
        if (current == patch.replacement) {
            DWORD protect = 0;
            if (!VirtualProtect(patch.slot, sizeof(void*), PAGE_READWRITE, &protect)) {
                restored = false;
                continue;
            }
            *reinterpret_cast<void**>(patch.slot) = patch.original;
            DWORD ignored = 0;
            VirtualProtect(patch.slot, sizeof(void*), protect, &ignored);
            current = *reinterpret_cast<void**>(patch.slot);
            if (current != patch.original) {
                restored = false;
            }
        }
        // 槽位已经不再指向本模块：可能是复原成功，也可能被另一个宿主接管。
        // 两种情况下本模块都不应再保留一个会被调用的原始函数指针。
        if (current != patch.replacement && patch.original_pointer) {
            *patch.original_pointer = nullptr;
        }
    }
    if (restored) {
        g_applied_slot_count = 0;
        g_applied_slots = {};
    }
    return restored;
}

// 槽位里的函数是否已经不在 mss32 的映像范围内 —— 只有这种情况才说明被别人先钩了；
// 也顺手排除了「槽位指向某个转发桩」之外的误判。
bool PointsInsideModule(const void* const address, const HMODULE module) {
    if (!address || !module) {
        return false;
    }
    const auto* const base = reinterpret_cast<const std::uint8_t*>(module);
    const auto* const dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return false;
    }
    const auto* const nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return false;
    }
    const auto* const target = reinterpret_cast<const std::uint8_t*>(address);
    return target >= base && target < base + nt->OptionalHeader.SizeOfImage;
}

// 只改 IAT 槽位，不碰代码段：没有 rel32 距离问题，也不需要校验函数序言字节。
bool PatchImportSlot(
    const HMODULE module,
    const ImportBinding& binding,
    const char* const module_name,
    PatchOutcome* const outcome) {
    auto* const base = reinterpret_cast<std::uint8_t*>(module);
    const auto* const dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        outcome->error = "game module has no DOS header";
        return false;
    }
    const auto* const nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        outcome->error = "game module has no NT header";
        return false;
    }
    const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!directory.VirtualAddress || !directory.Size) {
        outcome->unresolved = true;
        return true;
    }

    auto* descriptor = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(
        base + directory.VirtualAddress);
    for (; descriptor->Name; ++descriptor) {
        const auto* const dll = reinterpret_cast<const char*>(base + descriptor->Name);
        if (!EqualsAsciiCaseInsensitive(dll, module_name)) {
            continue;
        }
        const DWORD name_thunk = descriptor->OriginalFirstThunk
            ? descriptor->OriginalFirstThunk : descriptor->FirstThunk;
        auto* const lookup = reinterpret_cast<const IMAGE_THUNK_DATA32*>(base + name_thunk);
        auto* const iat = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + descriptor->FirstThunk);
        for (std::size_t index = 0; lookup[index].u1.AddressOfData; ++index) {
            if (lookup[index].u1.Ordinal & IMAGE_ORDINAL_FLAG32) {
                continue;
            }
            const auto* const by_name = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(
                base + lookup[index].u1.AddressOfData);
            if (std::strcmp(reinterpret_cast<const char*>(by_name->Name), binding.symbol) != 0) {
                continue;
            }
            auto& slot = iat[index].u1.Function;
            const auto current = reinterpret_cast<void*>(slot);
            const HMODULE miles = GetModuleHandleA(module_name);
            if (current == binding.replacement) {
                ++outcome->patched;
                return true;
            }
            // 未绑定的 IAT 槽位可能是 0，也可能是 hint/name 表的 RVA。两个数都小于
            // 主模块映像大小；真实函数地址在 mss32 的映像基址附近，不会落在这个范围。
            const auto current_address = reinterpret_cast<std::uintptr_t>(current);
            if (!current || !miles || current_address < nt->OptionalHeader.SizeOfImage) {
                // DllMain 里起的线程与加载器是并发的：还在绑定，等下一轮再看。
                outcome->unresolved = true;
                return true;
            }
            if (!PointsInsideModule(current, miles)) {
                // 已经指向别的模块：同进程里的另一个宿主副本（runtime.dll / modhost.dll）
                // 先装上了。让位，不要再套一层。
                outcome->already_overlaid = true;
                return true;
            }
            DWORD protect = 0;
            if (!VirtualProtect(&slot, sizeof(slot), PAGE_READWRITE, &protect)) {
                outcome->error = std::string("VirtualProtect failed for ") + binding.symbol;
                return false;
            }
            *binding.original = current;
            slot = reinterpret_cast<std::uintptr_t>(binding.replacement);
            if (reinterpret_cast<void*>(slot) != binding.replacement) {
                slot = reinterpret_cast<std::uintptr_t>(current);
                DWORD restore = 0;
                VirtualProtect(&slot, sizeof(slot), protect, &restore);
                *binding.original = nullptr;
                outcome->error = std::string("write verification failed for ") + binding.symbol;
                return false;
            }
            RecordSlotPatch({
                reinterpret_cast<void**>(&slot), current, binding.replacement, binding.original});
            DWORD ignored = 0;
            VirtualProtect(&slot, sizeof(slot), protect, &ignored);
            ++outcome->patched;
            return true;
        }
        outcome->error = std::string("missing import ") + binding.symbol;
        return false;
    }
    outcome->unresolved = true;
    return true;
}

PatchOutcome PatchAllBindings(const HMODULE module) {
    PatchOutcome outcome;
    const ImportBinding bindings[] = {
        {kFileReadSymbol, reinterpret_cast<void*>(&Hook_AilFileRead),
            reinterpret_cast<void**>(&g_original_file_read)},
        {kFileSizeSymbol, reinterpret_cast<void*>(&Hook_AilFileSize),
            reinterpret_cast<void**>(&g_original_file_size)},
        {kOpenStreamSymbol, reinterpret_cast<void*>(&Hook_AilOpenStream),
            reinterpret_cast<void**>(&g_original_open_stream)},
    };
    for (const auto& binding : bindings) {
        if (!PatchImportSlot(module, binding, kMilesModule, &outcome)) {
            RestorePatchedImports();
            return outcome;
        }
        if (outcome.unresolved || outcome.already_overlaid) {
            return outcome;
        }
    }
    return outcome;
}

}  // namespace

bool InstallMilesAudioOverlay(std::string* const error) {
    std::scoped_lock lock(g_install_mutex);
    if (g_installed) {
        if (error) {
            error->clear();
        }
        return true;
    }
    const HMODULE game = GetModuleHandleW(nullptr);
    if (!game) {
        if (error) {
            *error = "game module is unavailable";
        }
        return false;
    }

    PatchOutcome outcome;
    // DllMain 起的 bootstrap 线程可能早于加载器绑定完 launch.exe 的导入表，
    // 所以对「还没绑定」这种情况短暂重试，而不是直接放弃。
    constexpr int kMaxAttempts = 200;
    for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
        outcome = PatchAllBindings(game);
        if (outcome.patched == 3 || !outcome.unresolved || outcome.already_overlaid) {
            break;
        }
        Sleep(10);
    }

    auto& state = GetRuntimeState();
    if (outcome.already_overlaid) {
        // 另一个宿主副本已经接管，本模块不重复挂钩；如果先前轮次已写入自己的槽位，
        // 先复原，避免留下一条指向本模块的半安装链。
        if (!RestorePatchedImports()) {
            const std::string reason = "miles audio import rollback failed after shared seam";
            state.SetLastError("miles_audio_overlay: " + reason);
            if (error) {
                *error = reason;
            }
            return false;
        }
        // 另一个宿主副本已经接管，本模块不重复挂钩，但仍算「这一层在生效」。
        g_installed = true;
        AppendCriticalHookEventLog(
            "hook=miles_audio_overlay media=audio event=installed_shared"
            " note=sibling_module_owns_seam");
        if (error) {
            error->clear();
        }
        return true;
    }
    // file_read + file_size 是能工作的下限（读得到 + 探测得到），open_stream 只影响 BGM。
    if (!g_original_file_read || !g_original_file_size) {
        std::string reason = outcome.error.empty()
            ? "miles audio imports are not resolvable in the game module"
            : outcome.error;
        if (!RestorePatchedImports()) {
            reason += "; import rollback failed";
        }
        state.SetLastError("miles_audio_overlay: " + reason);
        if (error) {
            *error = reason;
        }
        return false;
    }

    g_installed = true;
    std::ostringstream log;
    log << "hook=miles_audio_overlay media=audio event=installed seams="
        << (g_original_open_stream ? 3 : 2)
        << " patched=" << outcome.patched;
    AppendCriticalHookEventLog(log.str());
    if (error) {
        error->clear();
    }
    return true;
}

bool IsMilesAudioOverlayInstalled() noexcept {
    return g_installed;
}

}  // namespace pal4::inject
