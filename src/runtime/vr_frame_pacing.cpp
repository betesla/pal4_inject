#include "vr_frame_pacing.h"
#include "pal4inject/ida_addresses.h"
#include <cstring>
#include <windows.h>
namespace pal4::inject {
namespace {
float threshold = 1.0F / 60.0F;
bool installed{}, active{};
} // namespace
bool InstallVrFramePacing(std::uintptr_t base, std::string *error) {
    if (installed)
        return true;
    auto *code = reinterpret_cast<unsigned char *>(
        ida::ResolveRuntimeAddress(base, ida::kVrFrameThresholdInstruction));
    std::uint32_t operand{};
    std::memcpy(&operand, code + 2, sizeof(operand));
    if (code[0] != 0xD8 || code[1] != 0x1D ||
        operand != ida::ResolveRuntimeAddress(base, ida::kVrNativeFrameThreshold)) {
        if (error)
            *error = "VR frame threshold instruction mismatch";
        return false;
    }
    DWORD protection{};
    if (!VirtualProtect(code, 6, PAGE_EXECUTE_READWRITE, &protection)) {
        if (error)
            *error = "VR frame threshold protection failed";
        return false;
    }
    const auto replacement = reinterpret_cast<std::uintptr_t>(&threshold);
    static_assert(sizeof(replacement) == 4);
    std::memcpy(code + 2, &replacement, 4);
    FlushInstructionCache(GetCurrentProcess(), code, 6);
    DWORD unused{};
    VirtualProtect(code, 6, protection, &unused);
    installed = true;
    return true;
}
void SetVrFramePacingActive(bool value) {
    active = installed && value;
    threshold = active ? 0.0F : 1.0F / 60.0F;
}
bool VrFramePacingActive() {
    return active;
}
} // namespace pal4::inject
