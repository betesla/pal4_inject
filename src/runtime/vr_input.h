#pragma once
#include <cstdint>
#include <windows.h>

namespace pal4::inject {
// A dashboard button must be released before it can become a game action.
class VrInputGate {
  public:
    bool Accept(bool available, bool activity) {
        if (!available) {
            wait_for_neutral_ = true;
            return false;
        }
        if (wait_for_neutral_ && activity)
            return false;
        wait_for_neutral_ = false;
        return true;
    }

  private:
    bool wait_for_neutral_{};
};

// Never falls back to the foreground window or system-wide SendInput.
bool PostVrWindowKey(HWND window, std::uint32_t key, bool key_up);
} // namespace pal4::inject
