#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace sound_check {
// Pinned SDK audio_diagnostic(): 20 ms per read, tone on frames [25,75).
constexpr unsigned tone_start = 25, speak_start = 75, total = 150;

struct Reading {
    unsigned frames = 0;
    unsigned peak = 0; // Maximum absolute PCM sample since the tone ended.
};

// The controller arms the meter before requesting an SDK job. Only the audio
// reader advances it. Publish count and peak together, without retaining PCM.
class Meter {
    static constexpr uint32_t disabled = UINT32_MAX;
    std::atomic<uint32_t> state{disabled};
    std::atomic<unsigned> envelope{};
public:
    void reset(bool checking) {
        envelope = 0;
        state = checking ? 0 : disabled;
    }

    void observe(const int16_t *pcm, size_t count) {
        const uint32_t value = state.load();
        const unsigned frames = value >> 16;
        if (frames >= total) return;
        unsigned current = 0;
        for (size_t i=0; i<count; ++i)
            current = std::max(current, unsigned(std::abs(int(pcm[i]))));

        // Instant attack, ~1.2 dB release per 20 ms read. Drop tone history
        // as the cue switches to speech, even if the UI skips a refresh.
        envelope = frames+1 == speak_start ? 0 : std::max(current, envelope.load()*7/8);
        unsigned peak = value & 0xffff;
        if (frames >= speak_start) peak = std::max(peak, current);
        state = ((frames + 1) << 16) | peak;
    }

    unsigned level() const { return envelope.load(); }

    Reading reading() const {
        const uint32_t value = state.load();
        return value == disabled ? Reading{} : Reading{value >> 16, value & 0xffff};
    }
};
} // namespace sound_check
