#pragma once

#include <algorithm>
#include <cstdint>

struct WifiSignal {
    static constexpr int size = 30;
    static constexpr int strong = -67, fair = -75;
    int8_t samples[size]{}; // Oldest first. Zero marks a missing reading.
    unsigned bars = 0;

    int latest() const { return samples[size-1]; }

    void append(int dbm) {
        if (dbm < -127 || dbm >= 0) dbm = 0;
        for (int i=1; i<size; ++i) samples[i-1] = samples[i];
        samples[size-1] = int8_t(dbm);
        // Only the icon and band label get hysteresis. Keep the graph raw.
        auto threshold = [this](int boundary, unsigned tier) {
            if (!bars) return boundary;
            return boundary + (bars >= tier ? -2 : 2);
        };
        if (!dbm) bars = 0;
        else if (dbm >= threshold(strong, 3)) bars = 3;
        else if (dbm >= threshold(fair, 2)) bars = 2;
        else bars = 1;
    }
};

// Owned by the display task. Never scan, retry a failed read or sample offline.
class WifiMonitor {
    WifiSignal signal{};
    uint32_t epoch = 0, last = 0;
    bool connected = false;
public:
    template<class Read>
    const WifiSignal &update(bool online, uint32_t losses, uint32_t now, Read read) {
        if (!online || losses != epoch) {
            signal = {};
            connected = false;
        }
        if (!online) return signal;
        if (connected) {
            const uint32_t seconds = (now - last) / 1000;
            if (!seconds) return signal;
            // Leave gaps after a stalled UI instead of backfilling samples.
            const unsigned slots = std::min<unsigned>(seconds, WifiSignal::size);
            for (unsigned i=1; i<slots; ++i) signal.append(0);
        }
        signal.append(read());
        last = now;
        connected = true;
        epoch = losses;
        return signal;
    }
};
