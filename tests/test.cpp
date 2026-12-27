#include "Controls.hpp"
#include "Screen.hpp"
#include "Settings.hpp"
#include "WifiSignal.hpp"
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

void signal_sampling() {
    WifiSignal signal;
    for (int value : {-128, 0, 1, INT32_MIN, INT32_MAX}) {
        signal.append(value);
        assert(!signal.bars && !signal.latest());
    }
    signal.append(-67);
    assert(signal.bars==3);
    for (int value : {-68, -69, -67, -68}) {
        signal.append(value);
        assert(signal.bars==3 && signal.latest()==value);
    }
    for (int value : {-70, -66, -77, -72}) {
        signal.append(value);
        assert(signal.bars==2);
    }
    signal.append(-78);
    assert(signal.bars==1);
    signal.append(-74);
    assert(signal.bars==1);
    signal.append(-73);
    assert(signal.bars==2);
    signal.append(-65);
    assert(signal.bars==3);
    signal.append(-100);
    assert(signal.bars==1);
    signal.append(0);
    signal.append(-75);
    assert(signal.bars==2);
    for (int i=1; i<=40; ++i) signal.append(-i);
    for (int i=0; i<30; ++i) assert(signal.samples[i]==-11-i);

    WifiMonitor monitor;
    int reads = 0, dbm = -48;
    auto sample = [&] { ++reads; return dbm; };
    const uint32_t start = UINT32_MAX-500;
    const auto &view = monitor.update(false,0,start,sample);
    assert(reads==0 && !view.latest());
    for (unsigned i=0; i<1000; ++i) monitor.update(true,0,start+i,sample);
    assert(reads==1 && view.latest()==-48);
    dbm = -81;
    monitor.update(true,0,start+1000,sample);
    assert(reads==2 && view.samples[28]==-48 && view.latest()==-81);
    monitor.update(true,0,start+4000,sample);
    assert(reads==3 && view.samples[26]==-81 && !view.samples[27] && !view.samples[28]);
    dbm = 0;
    monitor.update(true,0,start+5000,sample);
    assert(reads==4 && !view.bars && !view.latest() && view.samples[28]==-81);
    dbm = -67;
    monitor.update(true,1,start+5010,sample); // Reconnected between UI draws.
    assert(reads==5 && view.bars==3);
    for (int i=0; i<29; ++i) assert(!view.samples[i]);
    monitor.update(false,2,start+5020,sample);
    assert(reads==5 && !view.latest() && !view.bars);
    monitor.update(true,2,start+5030,sample);
    monitor.update(true,2,start+60000,sample);
    assert(reads==7 && view.latest()==-67);
    for (int i=0; i<29; ++i) assert(!view.samples[i]);
}

void signal_rendering() {
    WifiSignal signal;
    std::vector<Pixel> frame(width*height);
    View v{Mode::Live};
    v.signal = &signal;
    v.wifi = true;
    v.ending_in = 7;
    v.caption = "The header must not move this caption.";
    render(frame.data(),v);
    const auto original = frame;
    auto check = [&](int dbm, int bars, Pixel color) {
        signal.append(dbm);
        render(frame.data(),v);
        for (int i=0; i<3; ++i)
            assert(frame[(26-i*2)*width+201+7*i]==(i<bars ? color : rgb(39,54,71)));
        for (int y=0; y<height; ++y) for (int x=0; x<width; ++x)
            if (x<199 || x>217 || y<16 || y>28)
                assert(frame[y*width+x]==original[y*width+x]);
    };
    check(-55,3,rgb(74,236,196));
    check(-71,2,rgb(255,197,99));
    check(-90,1,rgb(255,127,122));
    signal.append(0);
    render(frame.data(),v);
    for (int i=0; i<3; ++i) {
        assert(frame[24*width+201+7*i]==rgb(161,181,202));
        assert(frame[21*width+201+7*i]==frame[0]);
    }
    v.wifi = false;
    check(-55,0,0);

    v = View{Mode::Ready};
    v.wifi = v.i2s = true;
    v.signal = &signal;
    signal = {};
    render(frame.data(),v);
    auto empty = frame;
    signal.append(-127);
    signal.append(0);
    signal.append(-1);
    render(frame.data(),v);
    for (int y=109; y<=162; ++y) {
        assert(frame[y*width+214]==empty[y*width+214]); // No line over a missing read.
        assert(frame[y*width+18]==empty[y*width+18]);   // No invented history.
    }
    assert(frame[157*width+207]==rgb(126,174,255));
    assert(frame[115*width+221]==rgb(74,236,196));
    for (int i=0; i<30; ++i) signal.append(i%2 ? -127 : -1);
    render(frame.data(),v);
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
    WifiSignal signal;
    for (int dbm : {-69,-70,-71,-69,-67,-63,-61,-60,-61,-62,-68,-72,-73,-72,-67,
                    -65,-64,-62,-63,-66,-66,-64,-58,-56,-54,-55,-58,-59,-57,-56})
        signal.append(dbm);
    for (int mode=0; mode<=int(Mode::Checked); ++mode) {
        View v{};
        v.mode = Mode(mode);
        v.wifi = mode >= int(Mode::Clock);
        v.signal = &signal;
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
    signal_sampling();
    signal_rendering();
    protocol();
    frames();
    std::puts("Controls, PCM, wire recovery and 16 display modes passed");
}
