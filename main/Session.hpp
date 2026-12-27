#pragma once
#include "Audio.hpp"
#include "Controls.hpp"
#include "Screen.hpp"
#include "live_esp32.h"
#include <cstdio>
#include <cstring>

// UI-owned except for the atomic meter shared with the SDK audio reader.
struct Session {
    using Mode = screen::Mode;
    sound_check::Meter meter;
    live_esp32_status_t status{};
    live_transcript_t transcript{};
    bool configured = false, i2s = false, online = false, timed = false;
    uint32_t losses = 0;
    bool running = false, checking = false, stopping = false, muted = false, started = false;
    bool demo = false, result = false, error = false;
    uint32_t since = 0, epoch = 0, ended = 0;
    // Local elapsed time only. Freeze before waiting for SDK shutdown.
    uint32_t call_ms = 0, muted_ms = 0, mute_since = 0;
    char message[144]{};
    const char *stop_reason = "";

    void start(bool check, uint32_t now) {
        audio::mute(false);
        status = {};
        epoch = losses;
        checking = check;
        meter.reset(check);
        auto err = check ? live_esp32_audio_test() : live_esp32_start();
        if (err != ESP_OK) {
            audio::mute(true);
            std::snprintf(message, sizeof message, "Controller busy. Try again.");
            result = error = true;
            ended = now;
            return;
        }
        since = now;
        call_ms = muted_ms = 0;
        stop_reason = "";
        result = stopping = started = muted = false;
        running = true;
    }

    void finish_clock(uint32_t now) {
        call_ms = now - since;
        if (muted) muted_ms += now - mute_since;
    }

    void stop(const char *reason, uint32_t now) {
        finish_clock(now);
        stop_reason = reason;
        stopping = true;
        audio::mute(true);
        live_esp32_stop();
    }

    void update(Press input, uint32_t now, bool engaged=false) {
        live_esp32_status(&status);
        if (!running) {
            // Never turn a tap on a local test result into a paid call.
            if (result && checking && input == Press::Tap) {
                result = false;
                return;
            }
            if (result && !(checking && engaged) && now-ended >= 8000) result = false;
            if (input == Press::Hold && audio::ready()) start(true, now);
            else if (input == Press::Tap) {
                if (!configured) { demo = !demo; result = false; }
                else if (online && timed && audio::ready()) start(false, now);
            }
            return;
        }

        // A start request is asynchronous. Ignore the previous idle snapshot.
        if (status.busy) started = true;
        if (!status.busy && (started || now-since > 1000)) {
            if (!stopping) finish_clock(now);
            running = false;
            audio::mute(true);
            result = true;
            ended = now;
            error = !checking && !status.finalized && !stopping;
            if (checking) {
                auto rms = std::strstr(status.status, "500Hz");
                std::snprintf(message, sizeof message, "%s", rms ? rms : status.status);
                error = !rms;
            } else if (status.finalized)
                std::snprintf(message, sizeof message, "%sLive confirmed the session closed.", stop_reason);
            else if (stopping)
                std::snprintf(message, sizeof message, "%sStopped locally. Server close unconfirmed.", stop_reason);
            else
                std::snprintf(message, sizeof message, "%s", status.status);
            return;
        }
        if (stopping) return;
        const bool audio_ready = audio::ready();
        if (input == Press::Hold ||
            should_stop(now-since, online && epoch == losses, audio_ready, checking)) {
            // Latch the first cause even if connectivity recovers before closure.
            stop(input == Press::Hold ? "BOOT held. " :
                 !audio_ready ? "Audio lost. " :
                 !online || epoch != losses ? "Wi-Fi lost. " : "Time limit. ", now);
        } else if (input == Press::Tap && status.active && !checking) {
            if (muted) muted_ms += now - mute_since;
            else mute_since = now;
            muted = !muted;
            audio::mute(muted);
            live_esp32_mute(muted);
        }
    }

    screen::View view(uint32_t now) {
        screen::View v{};
        v.wifi = online;
        v.i2s = i2s;
        if (running) {
            const uint32_t elapsed = now - since;
            v.seconds = elapsed / 1000;
            if (!checking && !stopping && elapsed < call_limit_ms &&
                call_limit_ms - elapsed <= 30000)
                v.ending_in = (call_limit_ms - elapsed + 999) / 1000;
            v.mode = stopping ? Mode::Stopping : checking ? Mode::Check :
                     !status.active ? Mode::Starting : muted ? Mode::Muted :
                     status.standby ? Mode::Standby : Mode::Live;
            if (v.mode == Mode::Check) v.check = meter.reading();
            v.level = checking ? meter.level() : status.mic_peak;
            if (!checking && status.active && status.transcript_has_text) {
                live_esp32_transcripts(&transcript);
                for (unsigned i=transcript.count; i>0; --i) {
                    const auto &block = transcript.blocks[i-1];
                    if (block.speaker != transcript.last_speaker) continue;
                    v.caption = block.text;
                    v.assistant = block.speaker == LIVE_SPEAKER_ASSISTANT;
                    break;
                }
            }
        } else if (result) {
            v.mode = error ? Mode::Error : checking ? Mode::Checked : Mode::Ended;
            v.detail = message;
            v.diagnostic_error = checking && error;
            if (v.mode == Mode::Checked) v.check = meter.reading();
            if (v.mode == Mode::Ended) {
                v.call_ms = call_ms;
                v.muted_ms = muted_ms;
            }
        } else if (!configured) v.mode = demo ? Mode::Demo : Mode::Setup;
        else if (!online) v.mode = Mode::Wifi;
        else if (!timed) v.mode = Mode::Clock;
        else if (!audio::ready()) v.mode = Mode::Usb;
        else v.mode = Mode::Ready;
        return v;
    }
};
