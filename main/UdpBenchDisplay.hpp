#pragma once
#include "Screen.hpp"

namespace udp_bench {
class CallDisplay {
    bool redraw = false;
    unsigned tick = 0;

    screen::View view() const {
        screen::View state{screen::Mode::Live};
        state.wifi = true;
        state.seconds = tick * screen::call_refresh_ms / 1000;
        state.level = (tick % 12) * 600;
        state.assistant = (state.seconds / 2) % 2;
        state.caption = state.assistant ? "Synthetic reply for the UDP test." : "Synthetic speech for the UDP test.";
        return state;
    }
public:
    unsigned presentations = 0;

    template<class Present> void begin(bool normal, Present present) {
        redraw = normal;
        tick = presentations = 0;
        present(view());
    }

    template<class Present> void refresh(Present present) {
        ++tick;
        auto state = view();
        if (redraw) {
            present(state);
            ++presentations;
        }
    }
};
} // namespace udp_bench
