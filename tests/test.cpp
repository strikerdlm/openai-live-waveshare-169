#include "Controls.hpp"
#include "Screen.hpp"
#include "Settings.hpp"
#include "Wire.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <random>

using namespace screen;

void buttons() {
    Button b;
    assert(b.update(true, 0) == Press::None);
    assert(b.update(true, 1700) == Press::None);
    assert(b.update(false, 1800) == Press::None);
    assert(b.update(false, 1840) == Press::None);
    b.update(true, 1910);
    b.update(false, 1920);
    assert(b.update(false, 2100) == Press::None);
    b.update(true, 2120);
    b.update(true, 2160);
    b.update(false, 2200);
    assert(b.update(false, 2235) == Press::Tap);
    assert(b.update(false, 2250) == Press::None);
    b.update(true, UINT32_MAX-500);
    b.update(true, UINT32_MAX-455);
    assert(b.update(true, 400) == Press::None);
    assert(b.update(true, 500) == Press::Hold);
    assert(b.update(true, 600) == Press::None);
    b.update(false, 650);
    assert(b.update(false, 700) == Press::None);
    assert(!should_stop(299999, true, true, false));
    assert(should_stop(300000, true, true, false));
    assert(should_stop(10, false, true, false));
    assert(!should_stop(10, false, true, true));
    assert(should_stop(10, true, false, true));
    Settings s{};
    assert(!s.valid());
    std::strcpy(s.key,"sk-dummy-for-host");
    std::strcpy(s.ssid,"example");
    std::strcpy(s.password,"abc12345");
    assert(s.valid());
    s.i2s = 2;
    assert(!s.valid());
    s.i2s = 1;
    s.key[8] = '\n';
    assert(!s.valid());
}

void protocol() {
    using namespace wire;
    assert(checksum(reinterpret_cast<const uint8_t *>("123456789"), 9) == 0x31c3);
    assert(microphone(INT32_MIN) == -32768 && microphone(INT32_MAX) == 32767);
    assert(microphone(16384) == 1 && microphone(0) == 0);
    assert(speaker(-32768) == -268435456 && speaker(32767) == 268427264);
    Frame f;
    std::array<uint8_t,payload> data{};
    for (size_t i=0; i<payload; ++i) data[i] = i;
    assert(!f.pack('M', 3, data.data(), payload-1));
    assert(!f.pack('S', 3, data.data(), payload+2));
    assert(!f.pack('S', 3, data.data(), 5));
    size_t n = f.pack('M', 3, data.data(), payload);
    assert(n == payload+overhead);
    Decoder decoder;
    unsigned count = 0;
    auto check = [&](char kind, uint8_t epoch, const uint8_t *bytes, size_t size) {
        assert(kind == 'M' && epoch == 3 && size == payload);
        assert(!std::memcmp(bytes, data.data(), size));
        ++count;
    };
    for (char c : std::string("garbagePL1Mxxx")) decoder.feed(c,check);
    for (size_t i=0; i<n/2; ++i) decoder.feed(f.bytes[i],check);
    f.bytes[90] ^= 8;
    for (size_t i=0; i<n; ++i) decoder.feed(f.bytes[i],check);
    assert(count == 0);
    f.bytes[90] ^= 8;
    for (size_t i=0; i<2*n; ++i) decoder.feed(f.bytes[i%n],check);
    assert(count == 2);
    // Cross-language wire fixture, consumed by the Python test on the host.
    FILE *out = std::fopen("packet.bin", "wb");
    assert(out && std::fwrite(f.bytes, 1, n, out) == n);
    std::fclose(out);
}

void frames() {
    static_assert(width==240 && height==280 && gap==20);
    constexpr size_t area = width*height;
    std::vector<Pixel> storage(area+2,0xdead);
    Pixel *frame = storage.data()+1;
    for (int mode=0; mode<=int(Mode::Checked); ++mode) {
        View v{};
        v.mode = Mode(mode);
        v.wifi = mode >= int(Mode::Clock);
        v.level = 8300;
        v.seconds = mode >= int(Mode::Standby) && mode <= int(Mode::Ended) ? 38 : 0;
        v.detail = "The session has ended.";
        if (v.mode == Mode::Ended) {
            v.seconds = 0;
            v.call_ms = 224000;
            v.muted_ms = 57000;
            v.detail = "Wi-Fi lost. Stopped locally. Server close unconfirmed.";
        }
        v.assistant = true;
        if (v.mode == Mode::Live)
            v.caption = "Bogotá está a unos 2.600 metros sobre el nivel del mar.";
        render(frame, v);
        assert(storage.front()==0xdead && storage.back()==0xdead);
        // Conservative 35 px round-corner mask.
        for (int y=0; y<height; ++y) for (int x=0; x<width; ++x) {
            int a = std::max(0, 34 - std::min(x,width-1-x));
            int b = std::max(0, 34 - std::min(y,height-1-y));
            if (a*a+b*b > 35*35) assert(frame[y*width+x]==frame[0]);
        }
        char name[32];
        std::snprintf(name,sizeof name,"screen-%02d.rgb565",mode);
        FILE *out = std::fopen(name,"wb");
        assert(out && std::fwrite(frame,sizeof(Pixel),area,out)==area);
        std::fclose(out);
    }
    View recap{Mode::Ended};
    recap.call_ms = 300000;
    for (unsigned n : {0u, 1u, 100u, 199u, 200u}) {
        recap.muted_ms = n * 1500;
        render(frame,recap);
        for (unsigned x=0; x<200; ++x)
            assert(frame[113*width+20+x]==(x<n ? rgb(255,197,99) : rgb(39,54,71)));
    }
    View v{Mode::Live};
    v.caption="one\ntwo\nthree\nfour\nfive";
    render(frame,v);
    auto original = storage;
    for (unsigned left = 30; left > 0; --left) {
        v.ending_in = left;
        render(frame,v);
        assert(storage != original);
        assert(std::equal(frame+width*40, frame+area, original.data()+1+width*40));
    }
    v.ending_in = 0;
    v.caption="ignored\ntwo\nthree\nfour\nfive";
    render(frame,v);
    assert(storage==original);
    std::mt19937 random(169);
    std::string text;
    for (int i=0; i<200; ++i) {
        text.clear();
        for (int j=0; j<255; ++j) text += char(1+random()%255);
        v.caption = text.c_str();
        render(frame, v);
    }
    for (auto sample : {"¿Hablas español? ¡Sí!", "One 🛰 signal", "\xe2\x82", "\n\n  \t", "…", "—"}) {
        v.caption = sample;
        render(frame,v);
    }
    std::string long_word(255,'W');
    v.caption = long_word.c_str();
    render(frame,v);
    assert(storage.front()==0xdead && storage.back()==0xdead);
}
int main() {
    buttons();
    protocol();
    frames();
    std::puts("Controls, PCM, wire recovery and 16 display modes passed");
}
