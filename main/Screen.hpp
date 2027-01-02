#pragma once

#include "SoundCheck.hpp"
#include <cstdint>

struct WifiSignal;

namespace screen {
constexpr int width = 240, height = 280, gap = 20;
constexpr unsigned call_refresh_ms = 125;
using Pixel = uint16_t; // Native RGB565. Swap to MSB-first at the panel boundary.
constexpr Pixel rgb(unsigned r, unsigned g, unsigned b) {
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
}

enum class Mode { Setup, Demo, Wifi, Clock, Usb, Ready, Starting, Standby, Live,
                  Muted, Stopping, Ended, Error, Check, Checked, UdpBench };
struct View {
    Mode mode = Mode::Setup;
    bool wifi = false;
    const WifiSignal *signal = nullptr; // Borrowed for a synchronous render.
    bool i2s = false;
    unsigned seconds = 0;
    unsigned level = 0; // 0..32768
    const char *caption = "";
    bool assistant = false;
    const char *detail = "";
    uint32_t call_ms = 0, muted_ms = 0; // Result screen only.
    sound_check::Reading check{};
    bool diagnostic_error = false;
    unsigned ending_in = 0; // Seconds left during the final warning, zero otherwise.
};

// Paint the material below all foreground ink into a width × height RGB565 frame.
void paint_glass(Pixel *pixels, bool ready, Pixel tint);
void render(Pixel *pixels, const View &view);
void init();
void present(const View &view);
} // namespace screen
