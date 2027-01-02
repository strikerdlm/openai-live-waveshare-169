// The real socket receiver and display policy, on loopback with a synthetic radio.
#include "UdpBenchDisplay.hpp"
#include "UdpReceiver.hpp"
#include <arpa/inet.h>
#include <cassert>
#include <csignal>
#include <cstdio>
#include <sys/socket.h>
#include <unistd.h>

int main() {
    std::signal(SIGPIPE, SIG_IGN);
    const int server = udp_bench::listen_control(0);
    assert(server >= 0);
    sockaddr_in address{};
    socklen_t size = sizeof address;
    assert(getsockname(server, reinterpret_cast<sockaddr *>(&address), &size) == 0);
    std::printf("%u\n", unsigned(ntohs(address.sin_port)));
    std::fflush(stdout);
    static udp_bench::CallDisplay display;
    static unsigned draws;
    const udp_bench::Board board{
        80, [](bool redraw) {
            draws = 0;
            display.begin(redraw, [](const screen::View &v) {
                assert(v.mode == screen::Mode::Live && v.level == 0 && v.seconds == 0);
                ++draws;
            });
        }, []() {
            for (unsigned i = 0; i < 8; ++i)
                display.refresh([](const screen::View &) { ++draws; });
            assert(draws == display.presentations + 1);
            return display.presentations;
        }, []() -> udp_bench::Radio { return {-76, 1, 1}; }};
    for (;;) {
        sockaddr_in peer{};
        socklen_t length = sizeof peer;
        const int client = accept(server, reinterpret_cast<sockaddr *>(&peer), &length);
        assert(client >= 0);
        udp_bench::receive_trial(client, peer, board);
        close(client);
    }
}
