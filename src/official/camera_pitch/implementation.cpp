#include "../legacy_features.h"

#include <algorithm>
#include <array>
#include <vector>
#include <cstring>
#include <string>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "pal4inject/camera_pitch_guard.h"
#include "pal4inject/camera_unlock_patch.h"
#include "pal4inject/ida_addresses.h"

namespace pal4::inject {
const float g_camera_pitch_limit_negative = -kCameraPitchLimitDegrees;
const float g_camera_pitch_limit_positive = kCameraPitchLimitDegrees;

namespace {

std::string FormatWindowsError(const DWORD code) {
    char* buffer = nullptr;
    const DWORD size = FormatMessageA(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        code,
        0,
        reinterpret_cast<LPSTR>(&buffer),
        0,
        nullptr);
    std::string text;
    if (size && buffer) {
        text.assign(buffer, size);
        LocalFree(buffer);
    } else {
        text = "Windows error " + std::to_string(code);
    }
    while (!text.empty() && (text.back() == '\r' || text.back() == '\n' || text.back() == ' ')) {
        text.pop_back();
    }
    return text;
}

struct PendingPatch {
    unsigned char* target = nullptr;
    std::size_t size = 0;
    std::array<unsigned char, 6> original{};
    std::array<unsigned char, 6> replacement{};
    DWORD protection = 0;
};

void RestoreProtections(std::vector<PendingPatch>& patches, std::size_t count) {
    while (count > 0) {
        auto& patch = patches[--count];
        DWORD previous = 0;
        VirtualProtect(patch.target, patch.size, patch.protection, &previous);
    }
}

bool ApplyCameraPitchUnlockPatch(std::uintptr_t module_base, std::string* error) {
    if (module_base == 0) {
        if (error) *error = "main module base is not initialized";
        return false;
    }

    const auto angle_patches = BuildCameraPitchUnlockPatches();
    const auto scale_patches = BuildCameraInputScalePatches();
    std::vector<PendingPatch> patches;
    patches.reserve(angle_patches.size() + scale_patches.size());
    for (const auto& patch : angle_patches) {
        auto* target = reinterpret_cast<unsigned char*>(
            ida::ResolveRuntimeAddress(module_base, patch.instruction_ea));
        std::uint32_t operand = 0;
        if (!target || target[0] != patch.expected_opcode_bytes[0] ||
            target[1] != patch.expected_opcode_bytes[1]) {
            if (error) *error = "camera unlock opcode mismatch at instruction";
            return false;
        }
        std::memcpy(&operand, target + 2, sizeof(operand));
        if (operand != patch.expected_operand_ea) {
            if (error) *error = "camera unlock operand mismatch at instruction";
            return false;
        }
        PendingPatch pending{};
        pending.target = target;
        pending.size = 6;
        std::memcpy(pending.original.data(), target, pending.size);
        pending.replacement = pending.original;
        const auto replacement = static_cast<std::uint32_t>(patch.replacement_operand);
        std::memcpy(pending.replacement.data() + 2, &replacement, sizeof(replacement));
        patches.push_back(pending);
    }
    for (const auto& patch : scale_patches) {
        auto* target = reinterpret_cast<unsigned char*>(
            ida::ResolveRuntimeAddress(module_base, patch.instruction_ea));
        if (!target || std::memcmp(target, patch.expected_bytes.data(), patch.expected_bytes.size()) != 0) {
            if (error) *error = "camera scale patch bytes mismatch";
            return false;
        }
        PendingPatch pending{};
        pending.target = target;
        pending.size = patch.expected_bytes.size();
        std::memcpy(pending.original.data(), target, pending.size);
        pending.replacement = pending.original;
        pending.replacement[2] = patch.replacement_displacement;
        patches.push_back(pending);
    }

    std::size_t protected_count = 0;
    for (auto& patch : patches) {
        if (!VirtualProtect(patch.target, patch.size, PAGE_EXECUTE_READWRITE, &patch.protection)) {
            const auto code = GetLastError();
            RestoreProtections(patches, protected_count);
            if (error) *error = "VirtualProtect failed: " + FormatWindowsError(code);
            return false;
        }
        ++protected_count;
    }
    // Verify once more after acquiring access so a competing patch cannot be
    // overwritten without detecting its changed bytes.
    for (const auto& patch : patches) {
        if (std::memcmp(patch.target, patch.original.data(), patch.size) != 0) {
            RestoreProtections(patches, protected_count);
            if (error) *error = "camera patch bytes changed during preparation";
            return false;
        }
    }
    for (const auto& patch : patches) {
        std::memcpy(patch.target, patch.replacement.data(), patch.size);
        FlushInstructionCache(GetCurrentProcess(), patch.target, patch.size);
    }
    RestoreProtections(patches, protected_count);
    return true;
}

int32_t PAL4_MOD_CALL InstallCameraPitch(uintptr_t image_base, char* buffer, uint32_t capacity) {
    std::string error;
    bool ok = false;
    try {
        ok = ApplyCameraPitchUnlockPatch(image_base, &error);
    } catch (...) {
        error = "camera patch preparation failed";
    }
    if (buffer && capacity) {
        const auto count = (std::min)(static_cast<size_t>(capacity - 1), error.size());
        std::memcpy(buffer, error.data(), count);
        buffer[count] = '\0';
    }
    return ok;
}

}  // namespace

const Pal4CameraPitchV1& LegacyCameraPitchImplementation() noexcept {
    static const Pal4CameraPitchV1 implementation{
        sizeof(Pal4CameraPitchV1), &InstallCameraPitch, &ClampCameraPitchAngle,
    };
    return implementation;
}

}  // namespace pal4::inject
