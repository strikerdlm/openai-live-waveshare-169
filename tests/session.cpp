// Run the same BOOT/UI controller with the public SDK types and a fake transport.
#include "Session.hpp"
#include <cassert>
#include <cstring>

using screen::Mode;
namespace {
live_esp32_status_t state{};
live_transcript_t text{};
bool attached = false, quiet = false, sdk_muted = false;
esp_err_t check_error = ESP_OK;
int starts = 0, checks = 0, stops = 0;
}
namespace audio {
bool ready() { return attached; }
void mute(bool value) { quiet = value; }
}
extern "C" {
void live_esp32_status(live_esp32_status_t *s) { *s = state; }
void live_esp32_transcripts(live_transcript_t *t) { *t = text; }
esp_err_t live_esp32_start() { ++starts; return ESP_OK; }
esp_err_t live_esp32_audio_test() { ++checks; return check_error; }
void live_esp32_stop() { ++stops; }
void live_esp32_mute(bool on) { sdk_muted = on; }
}

int main() {
    Session s;
    assert(s.view(0).mode == Mode::Setup);
    s.update(Press::Tap, 0);
    assert(s.view(0).mode == Mode::Demo && !starts);
    attached = true;
    s.update(Press::Hold, 100);
    assert(s.view(100).mode == Mode::Check && checks==1 && !starts);
    state.busy = true;
    s.update(Press::None, 500);
    state.busy = false;
    std::strcpy(state.status,"Opus/I2S complete: 500Hz mic RMS quiet=0.0 tone=2.0");
    s.update(Press::None, 3100);
    assert(s.view(3100).mode == Mode::Checked && quiet && !starts);
    s.configured = true;
    s.update(Press::Tap, 13000);
    assert(s.view(13000).mode == Mode::Wifi && !starts);
    s.online = true;
    s.update(Press::Tap, 13100);
    assert(s.view(13100).mode == Mode::Clock && !starts);
    s.timed = true;
    attached = false;
    s.update(Press::Tap, 13200);
    assert(s.view(13200).mode == Mode::Usb && !starts);
    attached = true;
    s.update(Press::None, 13300);
    assert(s.view(13300).mode == Mode::Ready && !starts);
    s.update(Press::Tap, 13400);
    assert(s.view(13400).mode == Mode::Starting && starts==1);
    state.busy = state.active = state.standby = true;
    s.update(Press::None, 13500);
    assert(s.view(13500).mode == Mode::Standby && !quiet);
    state.standby = false;
    state.transcript_has_text = true;
    text.count = 2;
    text.last_speaker = text.blocks[0].speaker = LIVE_SPEAKER_ASSISTANT;
    text.blocks[1].speaker = LIVE_SPEAKER_USER;
    std::strcpy(text.blocks[0].text, "Última palabra");
    s.update(Press::None, 14000);
    auto v = s.view(14000);
    assert(v.mode == Mode::Live && v.assistant && !std::strcmp(v.caption,"Última palabra"));
    s.update(Press::Tap, 15000);
    assert(s.view(15000).mode == Mode::Muted && sdk_muted && quiet);
    s.update(Press::Tap, 16000);
    assert(!sdk_muted && !quiet);
    ++s.losses; // Wi-Fi loss and recovery inside one display refresh
    s.update(Press::None, 16100);
    assert(s.view(16100).mode == Mode::Stopping && quiet && stops==1);
    state = {};
    s.update(Press::None, 17100);
    assert(s.view(17100).mode==Mode::Ended);
    assert(std::strstr(s.view(17100).detail,"unconfirmed"));
    assert(std::strstr(s.view(17100).detail,"Wi-Fi lost"));
    assert(s.view(17100).call_ms==2700 && s.view(17100).muted_ms==1000);
    s.update(Press::None, 28000);
    assert(starts==1 && s.view(28000).mode == Mode::Ready);

    for (int why=0; why<3; ++why) {
        attached = true;
        s.update(Press::Tap, 30000);
        state.busy = true;
        if (why==0) attached = false;
        s.update(why==1 ? Press::Hold : Press::None, why==2 ? 330000 : 31000);
        assert(quiet && s.stopping && stops == 2+why);
        state = {};
        state.finalized = true;
        s.update(Press::None, 331000);
        assert(!s.running && s.view(331000).mode==Mode::Ended);
        assert(std::strstr(s.view(331000).detail,"confirmed the session"));
        const char *reasons[] = {"Audio lost", "BOOT held", "Time limit"};
        assert(std::strstr(s.view(331000).detail,reasons[why]));
        assert(!s.view(331000).muted_ms);
    }
    // The timer crosses the uint32_t millisecond rollover during this call.
    const uint32_t start = UINT32_MAX - 250000;
    s.update(Press::Tap, start);
    state.busy = state.active = true;
    s.update(Press::None, start+269999);
    assert(!s.view(start+269999).ending_in);
    assert(s.view(start+270000).ending_in == 30);
    s.update(Press::Tap, start+290001);
    assert(s.view(start+290001).ending_in == 10 && quiet);
    assert(s.view(start+299999).ending_in == 1);
    s.update(Press::None, start+300000);
    assert(!s.view(start+300000).ending_in && s.stopping && quiet);
    s.update(Press::None, start+300001);
    assert(stops == 5);
    state = {};
    s.update(Press::None, start+300002);
    assert(std::strstr(s.view(start+300002).detail, "Time limit"));
    assert(std::strstr(s.view(start+300002).detail, "unconfirmed"));
    assert(s.view(start+300002).call_ms==300000 && s.view(start+300002).muted_ms==9999);

    // Two partial seconds combine across wrap. A remote close ends the last interval.
    const uint32_t t = UINT32_MAX-500;
    s.update(Press::Tap, t);
    state.busy = state.active = true;
    s.update(Press::Tap, t+100);
    s.update(Press::Tap, t+800);
    s.update(Press::Tap, t+1100);
    state = {};
    state.finalized = true;
    s.update(Press::None, t+1700);
    assert(s.view(t+1700).call_ms==1700 && s.view(t+1700).muted_ms==1300);
    assert(s.view(t+1700).mode==Mode::Ended);
    s.update(Press::None, t+9700);
    assert(!s.view(t+9700).call_ms && !s.view(t+9700).muted_ms);
    s.update(Press::Hold, t+9900);
    state.busy = true;
    s.update(Press::None, t+10000);
    state = {};
    std::strcpy(state.status, "500Hz ok");
    s.update(Press::None, t+12200);
    assert(s.view(t+12200).mode==Mode::Checked && !s.view(t+12200).call_ms);

    // A short peak between UI polls survives the final SDK snapshot.
    const int before = starts;
    s.update(Press::Hold, 20000);
    assert(s.view(20000).mode==Mode::Check && !s.view(20000).check.frames);
    state.busy = true;
    int16_t sample = INT16_MAX;
    for (int i=0; i<75; ++i) s.meter.observe(&sample,1);
    s.update(Press::None, 21500);
    assert(s.view(21500).check.frames==75 && !s.view(21500).check.peak);
    sample = -4600;
    s.meter.observe(&sample,1);
    assert(s.view(21520).level==4600);
    sample = 0;
    for (int i=0; i<74; ++i) s.meter.observe(&sample,1);
    state.busy = false;
    s.update(Press::None, 23000);
    assert(s.view(23000).mode==Mode::Checked && s.view(23000).check.peak==4600);
    assert(quiet && starts==before);
    // Don't expire a result under a finger, even through release debounce.
    s.update(Press::None, 31000, true);
    assert(s.view(31000).mode==Mode::Checked);
    s.update(Press::Tap, 31010);
    assert(s.view(31010).mode==Mode::Ready && starts==before);

    s.update(Press::Hold, 32000);
    assert(!s.view(32000).check.peak);
    state.busy = true;
    s.update(Press::Hold, 33000);
    assert(quiet && s.view(33000).mode==Mode::Stopping);
    state.busy = false;
    std::strcpy(state.status, "Audio test cancelled");
    s.update(Press::None, 33100);
    assert(s.view(33100).diagnostic_error && s.view(33100).mode==Mode::Error);
    s.update(Press::Tap, 33200);
    assert(s.view(33200).mode==Mode::Ready && starts==before);

    check_error = 1;
    s.update(Press::Hold, 34000);
    assert(s.view(34000).diagnostic_error && quiet);
    s.update(Press::Tap, 34100);
    assert(starts==before);
    s.update(Press::Tap, 34200);
    assert(starts==before+1 && !s.view(34200).diagnostic_error);
    s.meter.observe(&sample,1);
    assert(!s.meter.reading().frames);
}
