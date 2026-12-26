#pragma once
#include "Audio.hpp"
#include "Controls.hpp"
#include "Screen.hpp"
#include "live_esp32.h"
#include <cstdio>
#include <cstring>

// Only the UI task owns this state. The SDK synchronizes the two snapshots.
struct Session {
    using Mode = screen::Mode;
    live_esp32_status_t status{};
    live_transcript_t transcript{};
    bool configured = false, i2s = false, online = false, timed = false;
    uint32_t losses = 0;
    bool running = false, checking = false, stopping = false, muted = false, started = false;
    bool demo = false, result = false, error = false;
    uint32_t since = 0, epoch = 0, ended = 0;
    char message[144]{};

    void start(bool check, uint32_t now) {
        audio::mute(false);
        status = {};
        epoch = losses;
        auto err = check ? live_esp32_audio_test() : live_esp32_start();
        if (err != ESP_OK) {
            audio::mute(true);
            std::snprintf(message, sizeof message, "Controller busy. Try again.");
            result = error = true;
            ended = now;
            return;
        }
        checking = check;
        since = now;
        result = stopping = started = muted = false;
        running = true;
    }

    void stop() {
        stopping = true;
        audio::mute(true);
        live_esp32_stop();
    }

    void update(Press input, uint32_t now) {
        live_esp32_status(&status);
        if (!running) {
            if (result && now-ended >= 8000) result = false;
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
                std::snprintf(message, sizeof message, "Live confirmed the session closed.");
            else if (stopping)
                std::snprintf(message, sizeof message, "Stopped locally. Server close unconfirmed.");
            else
                std::snprintf(message, sizeof message, "%s", status.status);
            return;
        }
        if (stopping) return;
        if (input == Press::Hold ||
            should_stop(now-since, online && epoch == losses, audio::ready(), checking)) {
            stop();
        } else if (input == Press::Tap && status.active && !checking) {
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
            v.seconds = (now - since)/1000;
            v.level = status.mic_peak;
            v.mode = stopping ? Mode::Stopping : checking ? Mode::Check :
                     !status.active ? Mode::Starting : muted ? Mode::Muted :
                     status.standby ? Mode::Standby : Mode::Live;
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
        } else if (!configured) v.mode = demo ? Mode::Demo : Mode::Setup;
        else if (!online) v.mode = Mode::Wifi;
        else if (!timed) v.mode = Mode::Clock;
        else if (!audio::ready()) v.mode = Mode::Usb;
        else v.mode = Mode::Ready;
        return v;
    }
};
