#include "vr_input.h"

namespace pal4::inject {
bool PostVrWindowKey(HWND window, std::uint32_t key, bool key_up) {
    DWORD owner{};
    GetWindowThreadProcessId(window, &owner);
    if (owner != GetCurrentProcessId())
        return false;
    const auto scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX);
    LPARAM flags = 1 | (static_cast<LPARAM>(scan & 0xFF) << 16);
    if (scan & 0xFF00)
        flags |= static_cast<LPARAM>(1) << 24;
    if (key_up)
        flags |= static_cast<LPARAM>(0xC0000000U);
    return PostMessageW(window, key_up ? WM_KEYUP : WM_KEYDOWN, key, flags) != 0;
}
} // namespace pal4::inject
