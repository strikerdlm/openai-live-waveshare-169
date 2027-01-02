#include "UdpReceiver.hpp"
#include <algorithm>
#include <array>
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

namespace udp_bench {
namespace {
constexpr uint32_t start_magic = 0x504c4231;  // PLB1
constexpr uint32_t ready_magic = 0x504c5231;  // PLR1
constexpr uint32_t result_magic = 0x504c5331; // PLS1
constexpr unsigned interval_us = 20000, drain_us = 250000;
constexpr unsigned datagram_size = 80;
// A single receiver owns this array. Keep measurement storage out of PSRAM.
std::array<uint32_t, max_packets> arrival;

int64_t now_us() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return int64_t(ts.tv_sec) * 1000000 + ts.tv_nsec / 1000;
}

bool transfer(int fd, void *data, size_t size, bool writing) {
    auto *bytes = static_cast<uint8_t *>(data);
    while (size) {
        const auto n = writing ? send(fd, bytes, size, 0) : recv(fd, bytes, size, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        bytes += n;
        size -= n;
    }
    return true;
}

struct Trial {
    unsigned count, token, duplicates = 0, reordered = 0, next = 0;
    unsigned channel = 0, samples = 0;
    int weakest = 0, strongest = -128;

    bool sample(Radio radio, uint32_t epoch) {
        if (radio.epoch != epoch || (channel && radio.channel && channel != radio.channel))
            return false;
        if (radio.channel) channel = radio.channel;
        if (radio.dbm < 0 && radio.dbm >= -127) {
            weakest = std::min(weakest, radio.dbm);
            strongest = std::max(strongest, radio.dbm);
            ++samples;
        }
        return true;
    }

    void packet(const uint8_t *bytes, uint32_t elapsed) {
        uint32_t header[3];
        std::memcpy(header, bytes, sizeof header);
        const unsigned seq = ntohl(header[2]);
        if (ntohl(header[0]) != 0x504c4431 || ntohl(header[1]) != token || seq >= count) return;
        if (arrival[seq] != UINT32_MAX) {
            ++duplicates;
            return;
        }
        if (seq < next) ++reordered;
        next = std::max(next, seq + 1);
        arrival[seq] = htonl(elapsed);
    }
};

bool collect(int control, int udp, Trial &trial, const Board &board) {
    const auto first = board.radio();
    trial.sample(first, first.epoch);
    const int64_t start = now_us();
    int64_t deadline = start + int64_t(trial.count) * interval_us + 5000000;
    int64_t next_sample = start + 1000000;
    bool finished = false;
    while (true) {
        const int64_t now = now_us();
        if (now >= deadline) return finished && trial.sample(board.radio(), first.epoch);
        if (now >= next_sample) {
            if (!trial.sample(board.radio(), first.epoch)) return false;
            next_sample = now + 1000000;
        }
        const auto wait = std::min(deadline, next_sample) - now;
        timeval timeout{long(wait / 1000000), long(wait % 1000000)};
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(udp, &readable);
        FD_SET(control, &readable);
        const int n = select(std::max(control, udp) + 1, &readable, nullptr, nullptr, &timeout);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return false;
        if (n && FD_ISSET(udp, &readable)) {
            uint8_t bytes[datagram_size + 1];
            const auto len = recv(udp, bytes, sizeof bytes, 0);
            const auto received = now_us();
            if (len < 0) return false;
            if (len == datagram_size) trial.packet(bytes, uint32_t(received - start));
        }
        if (n && FD_ISSET(control, &readable)) {
            char done;
            if (recv(control, &done, 1, 0) != 1 || done != 'F' || finished) return false;
            finished = true;
            deadline = now_us() + drain_us;
        }
    }
}
} // namespace

int listen_control(uint16_t port) {
    const int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0) return -1;
    int reuse = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof reuse);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    if (bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof address) == 0 &&
        listen(fd, 1) == 0) return fd;
    close(fd);
    return -1;
}

void receive_trial(int control, const sockaddr_in &peer, const Board &board) {
    timeval timeout{3, 0};
    if (setsockopt(control, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout) ||
        setsockopt(control, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout)) return;
    uint32_t request[5];
    if (!transfer(control, request, sizeof request, false)) return;
    for (auto &word : request) word = ntohl(word);
    const auto [magic, token, count, redraw, port] = request;
    if (magic != start_magic || !count || count > max_packets || redraw > 1 ||
        port == 0 || port > 65535) return;

    const int udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (udp < 0) return;
    sockaddr_in remote = peer, local{};
    remote.sin_port = htons(port);
    socklen_t size = sizeof local;
    if (connect(udp, reinterpret_cast<sockaddr *>(&remote), sizeof remote) ||
        getsockname(udp, reinterpret_cast<sockaddr *>(&local), &size)) {
        close(udp);
        return;
    }
    std::fill_n(arrival.begin(), count, UINT32_MAX);
    Trial trial{count, token};
    uint32_t ready[] = {htonl(ready_magic), htonl(token), htonl(ntohs(local.sin_port)),
                        htonl(board.psram_mhz)};
    board.begin(redraw != 0);
    const bool complete = transfer(control, ready, sizeof ready, true) &&
                          collect(control, udp, trial, board);
    const unsigned redraws = board.end();
    close(udp);
    if (!complete) return;
    uint32_t result[] = {result_magic, token, count, trial.duplicates, trial.reordered, redraws,
                         trial.channel, unsigned(-trial.weakest),
                         trial.samples ? unsigned(-trial.strongest) : 0, trial.samples};
    for (auto &word : result) word = htonl(word);
    if (transfer(control, result, sizeof result, true))
        transfer(control, arrival.data(), count * sizeof(uint32_t), true);
}
} // namespace udp_bench
