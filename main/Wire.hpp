#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <algorithm>

namespace wire {
constexpr size_t samples = 480, payload = 2*samples, header = 7, overhead = header + 2;
constexpr uint8_t idle = 0, capture = 1, muted = 2;

// CRC-16/XMODEM protects framing against line noise, not against an untrusted host.
inline uint16_t checksum(const uint8_t *p, size_t n) {
    uint16_t crc = 0;
    while (n--) {
        crc ^= *p++ << 8;
        for (int i=0; i<8; ++i)
            crc = (crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0);
    }
    return crc;
}

inline bool valid(uint8_t kind, size_t len) {
    return (kind == 'H' && len == 0) || (kind == 'C' && len == 1) ||
           (kind == 'M' && len == payload) ||
           (kind == 'S' && len > 0 && len <= payload && len % 2 == 0);
}
struct Frame {
    uint8_t bytes[overhead + payload]{};
    size_t pack(char kind, uint8_t epoch, const void *data, size_t n) {
        if (!valid(kind, n)) return 0;
        std::memcpy(bytes, "PL1", 3);
        bytes[3] = kind;
        bytes[4] = epoch;
        bytes[5] = n;
        bytes[6] = n >> 8;
        if (n) std::memcpy(bytes+header, data, n);
        uint16_t crc = checksum(bytes, header+n);
        bytes[header+n] = crc;
        bytes[header+n+1] = crc >> 8;
        return overhead+n;
    }
};
class Decoder {
    Frame frame;
    size_t used = 0;
    void discard(size_t n) {
        used -= n;
        if (used) std::memmove(frame.bytes, frame.bytes+n, used);
    }
public:
    template<class Handler> void feed(uint8_t byte, Handler emit) {
        auto b = frame.bytes;
        b[used++] = byte;
        while (used >= 3) {
            if (std::memcmp(b,"PL1",3)) { discard(1); continue; }
            if (used < header) return;
            size_t n = b[5] | b[6]<<8;
            if (!valid(b[3], n)) { discard(1); continue; }
            if (used < overhead+n) return;
            if (checksum(b, header+n) != (b[header+n] | b[header+n+1]<<8)) {
                discard(1);
                continue;
            }
            emit(b[3], b[4], b+header, n);
            discard(overhead+n);
        }
    }
};
inline int16_t microphone(int32_t left) {
    // The 24-bit microphone is left-aligned in a 32-bit slot. Add 12 dB and saturate.
    return int16_t(std::clamp<int32_t>(left / 16384, -32768, 32767));
}
inline int32_t speaker(int16_t mono) {
    return int32_t(mono) * 8192; // -18 dB, duplicate into both slots.
}
} // namespace wire
