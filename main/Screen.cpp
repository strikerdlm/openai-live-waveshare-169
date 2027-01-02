#include "Screen.hpp"
#include "WifiSignal.hpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace screen {
namespace {
struct Glyph {
    uint16_t index;
    uint8_t advance, w, h;
    int8_t dx, dy;
};
struct Font { const uint8_t *data; const Glyph *glyphs; };
#include "font_data.hpp"

namespace glass {
#include "glass_data.hpp"
}

constexpr Pixel bg = rgb(10, 16, 26), white = rgb(243, 247, 255);
constexpr Pixel gray = rgb(161, 181, 202), mint = rgb(74, 236, 196);
constexpr Pixel blue = rgb(126, 174, 255), yellow = rgb(255, 197, 99);
constexpr Pixel coral = rgb(255, 127, 122), line = rgb(39, 54, 71);
constexpr Pixel inactive_signal = rgb(96, 120, 144);

Pixel blend(Pixel a, Pixel b, int t) {
    auto channel = [=](int shift, int mask) {
        return (((((a >> shift) & mask) * (15 - t) + ((b >> shift) & mask) * t)
                + 7) / 15) << shift;
    };
    return channel(11, 31) | channel(5, 63) | channel(0, 31);
}

template<size_t N>
void paint_spans(Pixel *out, const uint16_t (&words)[N]) {
    const auto *p = words;
    while (p != words + N) {
        const unsigned command = *p++;
        const unsigned count = 2 * (command & 0x3fff);
        if (command & 0x8000) {
            std::copy_n(p, count, out);
            p += count;
        } else if (command & 0x4000) {
            const Pixel even = p[0], odd = p[1];
            p += 2;
            for (unsigned i=0; i<count; i+=2) {
                out[i] = even;
                out[i+1] = odd;
            }
        } else {
            std::fill_n(out, count, *p++);
        }
        out += count;
    }
}

template<size_t N>
void tint_reflection(Pixel *out, const uint16_t (&mask)[N], Pixel tint) {
    for (auto entry : mask) {
        auto &pixel = out[entry >> 4];
        pixel = blend(pixel, tint, entry & 15);
    }
}

// Read one scalar. Unsupported symbols occupy one fallback glyph, never one per byte.
int next(const char *&p) {
    auto first = static_cast<unsigned char>(*p++);
    if (first < 128) return first;
    int n = first >= 0xc2 && first <= 0xdf ? 1 : first >= 0xe0 && first <= 0xef ? 2 :
            first >= 0xf0 && first <= 0xf4 ? 3 : 0;
    if (!n) return '?';
    int cp = first & (0x7f >> (n+1));
    for (int i=0; i<n; ++i) {
        if ((*p & 0xc0) != 0x80) return '?';
        cp = (cp << 6) | (*p++ & 63);
    }
    if (cp == 0x2018 || cp == 0x2019) return '\'';
    if (cp == 0x201c || cp == 0x201d) return '"';
    if (cp >= 0x2010 && cp <= 0x2015) return '-';
    if (cp == 0x2026) return '.';
    return cp;
}

const Glyph &glyph(const Font &f, int c) {
    if (c >= 32 && c <= 126) return f.glyphs[c - 31];
    if (c >= 160 && c < 384) return f.glyphs[c - 64];
    return f.glyphs['?' - 31];
}

int measure(const Font &f, const char *p) {
    int result = 0;
    while (*p) result += glyph(f, next(p)).advance;
    return result;
}

struct Canvas {
    Pixel *pixels;
    void dot(int x, int y, Pixel color, int alpha = 15) {
        assert(x >= 0 && x < width && y >= 0 && y < height);
        if (x >= 0 && x < width && y >= 0 && y < height && alpha) {
            auto &pixel = pixels[y * width + x];
            pixel = alpha == 15 ? color : blend(pixel, color, alpha);
        }
    }
    void bar(int x, int center, int radius, Pixel color) {
        for (int y=-radius; y<=radius; ++y) {
            int half = (y == radius || y == -radius) ? 1 : 2;
            for (int dx=-half; dx<=half; ++dx) dot(x+dx, center+y, color);
        }
    }
    void text(int x, int base, const Font &f, const char *p, Pixel color,
              const char *end=nullptr) {
        while (*p && (!end || p < end)) {
            const auto &g = glyph(f, next(p));
            for (int y=0; y<g.h; ++y) {
                for (int i=0; i<g.w; ++i) {
                    int pos = y*g.w + i;
                    uint8_t byte = f.data[g.index + pos/2];
                    int alpha = pos % 2 ? byte & 15 : byte >> 4;
                    if (alpha) dot(x+g.dx+i, base-g.h-g.dy+y, color, alpha);
                }
            }
            x += g.advance;
        }
    }
    void centered(int y, const Font &f, const char *p, Pixel color) {
        int w = measure(f, p);
        assert(w <= width - 24);
        text((width-w)/2, y, f, p, color);
    }
    void paragraph(const char *p) {
        // Keep the tail of an expanding caption. Store only four line spans.
        struct Span { const char *first, *end; } rows[4]{};
        int count = 0;
        while (*p) {
            while (*p && static_cast<unsigned char>(*p) <= 32) ++p;
            if (!*p) break;
            const char *first = p, *space = nullptr;
            int length = 0;
            while (*p && *p != '\n') {
                const char *before = p;
                int c = next(p);
                if (c == ' ') space = before;
                length += glyph(font18, c).advance;
                if (length > 204) {
                    p = space && space > first ? space : before;
                    break;
                }
            }
            rows[count++ % 4] = {first, p};
        }
        int start = std::max(0, count - 4);
        for (int i=start; i<count; ++i) {
            auto span = rows[i % 4];
            text(18, 169 + 22*(i-start), font18, span.first, white, span.end);
        }
        if (count > 4) bar(9, 163, 3, gray);
    }
};

// 30 segments, each covering 2 dB. Keep nonzero signals below the scale
// visible and show 0 dBFS only at a magnitude of at least 32767.
constexpr int silence = -100;
int decibels(unsigned level) {
    if (level >= 32767) return 0;
    if (!level) return silence;
    return std::min(-1, int(std::round(20.0f * std::log10(level / 32768.0f))));
}

int segments(int db) {
    return db == silence ? 0 : std::max(1, 30 + db / 2);
}

void sound_panel(Canvas &canvas, const View &v) {
    const bool done = v.mode == Mode::Checked;
    const auto frames = std::min(v.check.frames, sound_check::total);
    const bool speak = done || frames >= sound_check::speak_start;
    const bool tone = frames >= sound_check::tone_start;
    const auto peak = v.check.peak;
    const bool high = peak >= 32767;
    const Pixel accent = high ? coral : done && !peak ? yellow : speak ? mint : blue;
    const int held = decibels(peak);
    const int current = decibels(v.level);
    const int db = speak ? held : current;
    char value[24];
    if (db >= -60) std::snprintf(value, sizeof value, "%d dBFS", db);
    const char *label = db == silence ? "Silent" : db < -60 ? "< -60 dBFS" : value;
    const char *source = v.i2s ? "I2S mic" : "USB mic";
    canvas.text(18, 100, font16, speak && !done ? "Mic peak" : source, gray);
    canvas.text(222-measure(font16, label), 100, font16, label, accent);
    const int lit = segments(done ? held : current);
    for (int i=0; i<30; ++i) {
        const Pixel color = i >= 28 ? coral : i >= 24 ? yellow : mint;
        const bool marker = !done && speak && i+1 == segments(held);
        canvas.bar(18+7*i, 121, marker ? 14 : 10,
                   marker ? white : i < lit ? color : line);
    }
    // Reference at -12 dBFS, where the green segments turn amber.
    for (int y=0; y<4; ++y)
        for (int x=-y; x<=y; ++x) canvas.dot(182+x, 136+y, yellow);
    if (done) {
        canvas.centered(162, font18, high ? "Lower input gain" :
                        !peak ? "Check mic input" : "Peak after tone", accent);
        // Keep the SDK's 500 Hz measurements separate from broadband peak.
        char quiet[8], tone_rms[8];
        if (std::sscanf(v.detail, "500Hz mic RMS quiet=%7[0-9.] tone=%7[0-9.]",
                        quiet, tone_rms) == 2) {
            canvas.text(18, 195, font16, "Quiet · 500 Hz RMS", gray);
            canvas.text(18, 222, font16, "Tone · 500 Hz RMS", gray);
            canvas.text(222-measure(font16, quiet), 195, font16, quiet, white);
            canvas.text(222-measure(font16, tone_rms), 222, font16, tone_rms, white);
        } else {
            canvas.centered(207, font16, "RMS unavailable", gray);
        }
    } else {
        canvas.centered(165, font18, speak ? "Speak now" :
                        tone ? "Listen for the tone" : "Stay quiet", accent);
        canvas.centered(191, font16, speak ? "Aim near -12 dBFS" :
                        "Speak after the tone", gray);
        const unsigned progress = frames * 204 / sound_check::total;
        for (unsigned x=0; x<204; ++x)
            for (int y=214; y<220; ++y)
                canvas.dot(18+x, y, x < progress ? accent : line);
    }
}

struct Copy {
    const char *title, *label, *body, *hint;
    Pixel color;
};

Copy copy(const View &v) {
    const char *route = v.i2s ? "I2S audio" : "USB audio";
    constexpr auto controls = "Tap to mute  ·  Hold to end";
    switch (v.mode) {
    case Mode::Setup: return {"Setup", "Offline", "Add Wi-Fi and your API key to the private flash partition.", "Tap BOOT for demo", yellow};
    case Mode::Demo: return {"Preview", "Sample caption", "¡Hola! I can show your conversation here, one phrase at a time.", "Tap BOOT to return", mint};
    case Mode::Wifi: return {"Connecting", "Wi-Fi", "Looking for the saved 2.4 GHz network.", "Hold for audio check", blue};
    case Mode::Clock: return {"Setting time", "Wi-Fi connected", "Waiting for network time. Check access to NTP.", "Hold for audio check", blue};
    case Mode::Usb: return {"USB audio", "Connect a computer", "Run bridge.py with your board's serial port to use a headset.", "Waiting for bridge", yellow};
    case Mode::Ready: return {"Ready", v.i2s ? "I2S audio · Mic off" : "USB audio · Mic off",
                              "Tap BOOT to start", "Hold for audio check", mint};
    case Mode::Starting: return {"Connecting", route, "Opening a Live session. Your microphone will turn on.", "Hold to cancel", blue};
    case Mode::Muted: return {"Muted", "Microphone off", "You can still hear the assistant.", "Tap to talk  ·  Hold to end", yellow};
    case Mode::Stopping: return {"Ending", "Microphone off", "Waiting for the session to close.", "Please wait", gray};
    case Mode::Ended: return {"Call ended", "Microphone off", v.detail, "Tap to start again", mint};
    case Mode::Error:
        if (v.diagnostic_error) return {"Check stopped", route, v.detail, "Tap back  ·  Hold to retest", coral};
        return {"Check setup", route, v.detail, "Tap to retry", coral};
    case Mode::Check: return {"Sound check", "", "", "Local only  ·  Hold to stop", blue};
    case Mode::Checked: return {"Test ended", "", "", "Tap back  ·  Hold to retest", mint};
    case Mode::UdpBench: return {"UDP bench", "Local network", v.detail, "Run udp_bench.py", blue};
    case Mode::Standby: return {"Standby", "Microphone on", "Speak to resume. Audio is still streaming.", controls, mint};
    case Mode::Live: return {"Live", "Microphone on", "Say hello to begin.", controls, v.assistant ? blue : mint};
    }
    return {"", "", "", "", gray};
}

Pixel signal_color(unsigned bars) {
    return bars == 3 ? mint : bars == 2 ? yellow : bars == 1 ? coral : gray;
}

void signal_graph(Canvas &canvas, const WifiSignal &signal) {
    constexpr int top = 115, bottom = 157;
    // Fixed scale from -90 to -40 dBm. Only clip the plot, never the readout.
    auto row = [=](int dbm) {
        return bottom - (std::clamp(dbm, -90, -40)+90)*(bottom-top)/50;
    };
    for (int x=18; x<=221; x+=5) {
        canvas.dot(x, row(WifiSignal::strong), line);
        canvas.dot(x, row(WifiSignal::strong)+1, line);
    }
    for (int i=0; i<WifiSignal::size; ++i) {
        const int sample = signal.samples[i];
        if (!sample) continue;
        const int x = 18 + 7*i, y = row(sample);
        const int prev = i ? signal.samples[i-1] : 0;
        const int start = prev ? row(prev) : y;
        // Walk columns and fill steep steps so adjacent samples stay connected.
        int previous = start;
        for (int dx=prev ? -6 : 0; dx<=0; ++dx) {
            // Interpolate in sevenths of a pixel for soft edges on gentle slopes.
            const int scaled = 7*y + (y-start)*dx;
            const int current = scaled/7, fraction = (scaled%7)*2;
            for (int j=current+1; j<=bottom; ++j)
                canvas.dot(x+dx, j, blue, 1 + (bottom-j)*5/(bottom-top));
            canvas.dot(x+dx, current-1, blue, 15-fraction);
            canvas.dot(x+dx, current+1, blue, fraction);
            for (int j=std::min(current,previous); j<=std::max(current,previous); ++j)
                canvas.dot(x+dx, j, blue);
            previous = current;
        }
        if (i == WifiSignal::size-1) {
            for (int dy=-5; dy<=5; ++dy) for (int dx=-5; dx<=5; ++dx) {
                int radius2 = dx*dx + dy*dy;
                if (radius2 <= 25)
                    canvas.dot(x+dx, y+dy, radius2 <= 10 ? signal_color(signal.bars) : bg);
            }
        }
    }
}

void ready_panel(Canvas &canvas, const View &v, const Copy &c) {
    const WifiSignal empty{};
    const WifiSignal &signal = v.signal ? *v.signal : empty;
    canvas.centered(73, font28, c.title, white);
    const char *label = signal.bars == 3 ? "Wi-Fi · Strong" :
                        signal.bars == 2 ? "Wi-Fi · Fair" :
                        signal.bars == 1 ? "Wi-Fi · Weak" : "Wi-Fi · Online";
    char value[16] = "-- dBm";
    if (signal.latest())
        std::snprintf(value, sizeof value, "%d dBm", signal.latest());
    canvas.text(18, 101, font16, label, signal_color(signal.bars));
    canvas.text(222-measure(font16, value), 101, font16, value, white);
    signal_graph(canvas, signal);
    canvas.text(18, 180, font16, "Last 30 s", gray);
    canvas.text(188, 180, font16, "Now", gray);
    canvas.centered(201, font16, c.label, gray);
    canvas.centered(239, font18, c.body, white);
    canvas.centered(262, font16, c.hint, gray);
}

} // namespace

void paint_glass(Pixel *pixels, bool ready, Pixel tint) {
    paint_spans(pixels, glass::top);
    auto *foot = pixels + glass::glass_split * width;
    if (ready) {
        paint_spans(foot, glass::ready_foot);
        tint_reflection(foot + glass::ready_foot_origin, glass::ready_foot_glint, tint);
    } else {
        paint_spans(foot, glass::foot);
        tint_reflection(foot + glass::foot_origin, glass::foot_glint, tint);
    }
}

void render(Pixel *pixels, const View &v) {
    const Copy c = copy(v);
    paint_glass(pixels, v.mode == Mode::Ready, c.color);
    Canvas canvas{pixels};
    const bool captions = (v.mode == Mode::Live || v.mode == Mode::Muted) && v.caption[0];
    canvas.bar(25, 22, 4, mint);
    canvas.bar(32, 22, 9, mint);
    canvas.bar(39, 22, 6, mint);
    if (v.ending_in) {
        char left[8];
        std::snprintf(left, sizeof left, "%us", v.ending_in % 100);
        canvas.text(50, 28, font16, "Ends in", yellow);
        canvas.text(148, 28, font16, left, v.ending_in <= 10 ? coral : yellow);
    } else canvas.text(50, 28, font16, "Pocket Live", white);
    if (!v.ending_in && (v.seconds || v.mode == Mode::Live || v.mode == Mode::Standby || v.mode == Mode::Muted)) {
        char time[8];
        std::snprintf(time, sizeof time, "%02u:%02u", v.seconds/60 % 100, v.seconds % 60);
        canvas.text(148, 28, font16, time, gray);
    }
    // Views without a monitor retain the original connection-only icon.
    const unsigned bars = v.signal ? v.signal->bars : 3;
    for (unsigned i=0; i<3; ++i) {
        if (v.wifi && !bars) canvas.bar(201+7*i, 24, 1, gray);
        else canvas.bar(201+7*i, 26-i*2, 2+i*2, v.wifi && i<bars ? signal_color(bars) : inactive_signal);
    }
    if (v.mode == Mode::Ready) {
        ready_panel(canvas, v, c);
        return;
    }
    canvas.centered(73, font28, c.title, white);
    const bool check = v.mode == Mode::Check || v.mode == Mode::Checked;
    if (check) sound_panel(canvas, v);
    else if (v.mode == Mode::Ended && v.call_ms) {
        const unsigned call = v.call_ms / 1000;
        const unsigned muted = v.muted_ms / 1000;
        char times[40];
        std::snprintf(times, sizeof times, "Call %02u:%02u   Muted %02u:%02u",
                      call / 60, call % 60, muted / 60, muted % 60);
        canvas.centered(102, font16, times, white);
        // The amber portion represents the share muted, not the order of events.
        const unsigned filled = static_cast<uint64_t>(v.muted_ms) * 200 / v.call_ms;
        for (unsigned x=0; x<200; ++x)
            for (int y=112; y<117; ++y)
                canvas.dot(20+x, y, x < filled ? yellow : line);
    } else {
        constexpr int wave[] = {1,2,3,5,4,2,4,7,9,4,3,5,9,14,8,5,11,16,12,8,4,7,11,7,5,2,4,6,3,2,1};
        const bool quiet = v.mode == Mode::Muted || v.mode == Mode::Stopping;
        for (int i=0; i<31; ++i) {
            int gain = v.mode == Mode::Live ?
                3 + std::min(v.level / 600u, 13u) : 13;
            int radius = quiet ? 1 : 1 + gain * wave[i] / 16;
            canvas.bar(15 + 7*i, 103, radius, blend(c.color, quiet ? c.color : blue, i/2));
        }
    }
    if (!check) {
        canvas.text(18, 144, font16, captions ? (v.assistant ? "Assistant" : "You") : c.label, c.color);
        canvas.paragraph(captions ? v.caption : c.body);
    }
    canvas.centered(266, font16, c.hint, gray);
}
} // namespace screen
