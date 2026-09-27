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

// Delay thumb-click mappings briefly so a near-simultaneous chord cannot leak
// either single action. Once a single is committed, it stays a single gesture
// until both buttons are released. Other gamepad buttons are never delayed.
class VrUiChord {
  public:
    static constexpr std::uint16_t left = 0x40, right = 0x80, mask = left | right;
    struct Result {
        std::uint16_t buttons;
        bool toggle;
    };
    void Reset() {
        phase_ = blocked;
        pending_ = 0;
    }
    Result Update(std::uint16_t buttons, std::uint32_t now) {
        const auto thumbs = static_cast<std::uint16_t>(buttons & mask);
        auto filtered = static_cast<std::uint16_t>(buttons & ~mask);
        if (phase_ == blocked) {
            if (!thumbs)
                phase_ = idle;
            return {filtered, false};
        }
        if (phase_ == single) {
            if (!thumbs)
                phase_ = idle;
            return {buttons, false};
        }
        if (phase_ == idle && thumbs) {
            phase_ = pending;
            pending_ = thumbs;
            started_ = now;
        }
        if (phase_ == pending) {
            if (thumbs == mask) {
                Reset();
                return {filtered, true};
            }
            if (!thumbs || now - started_ >= 150) {
                // A quick tap is replayed for one poll, then released normally.
                filtered |= thumbs ? thumbs : pending_;
                phase_ = thumbs ? single : idle;
            }
        }
        return {filtered, false};
    }

  private:
    enum Phase { idle, pending, single, blocked } phase_{blocked};
    std::uint16_t pending_{};
    std::uint32_t started_{};
};

// Never falls back to the foreground window or system-wide SendInput.
bool PostVrWindowKey(HWND window, std::uint32_t key, bool key_up);
} // namespace pal4::inject
