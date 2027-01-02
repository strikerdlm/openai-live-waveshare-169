#pragma once
#include <cstdint>

struct sockaddr_in;

namespace udp_bench {
constexpr uint16_t control_port = 47169;
constexpr unsigned max_packets = 3000;

struct Radio {
    int dbm;
    unsigned channel;
    uint32_t epoch;
};
struct Board {
    unsigned psram_mhz;
    void (*begin)(bool redraw); // Returns after the common initial frame is visible.
    unsigned (*end)();          // Returns the number of subsequent presentations.
    Radio (*radio)();
};

int listen_control(uint16_t port);
// Serve one TCP client at a time. UDP data comes from that client's declared port.
void receive_trial(int control, const sockaddr_in &peer, const Board &board);
} // namespace udp_bench
