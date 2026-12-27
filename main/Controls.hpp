#pragma once
#include <cstdint>

enum class Press { None, Tap, Hold };

class Button {
    bool raw = false, down = false, used = false, armed = false;
    uint32_t changed = 0, since = 0;
public:
    bool engaged() const { return raw || down; }
    Press update(bool pressed, uint32_t now) {
        if (pressed != raw) { raw = pressed; changed = now; }
        if (now - changed < 35) return Press::None;
        // A button held through reset must be released before it can act.
        if (!armed) { armed = !raw; return Press::None; }
        if (down != raw) {
            down = raw;
            if (!down) return used ? Press::None : Press::Tap;
            since = now;
            used = false;
        }
        if (down && !used && now - since >= 900) {
            used = true;
            return Press::Hold;
        }
        return Press::None;
    }
};

constexpr uint32_t call_limit_ms = 5 * 60 * 1000;
inline bool should_stop(uint32_t elapsed, bool online, bool audio, bool diagnostic) {
    return !audio || (!diagnostic && (!online || elapsed >= call_limit_ms));
}
