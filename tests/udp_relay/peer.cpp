#include "socket.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

// An ordinary UDP program: udp_peer ROLE DIRECTORY RELAY_PORT [SEND EXPECT]
//
// It publishes its own port in DIRECTORY/ROLE.port, creates ROLE.ready and
// logs each arrival in ROLE.log as "steady-clock-ns source-port payload".
namespace {
using namespace std::chrono_literals;
using udp_relay_tests::UdpSocket;
namespace fs = std::filesystem;

struct Arrivals {
    std::ofstream log;

    void add(const udp_relay_tests::Datagram &datagram) {
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        log << std::chrono::duration_cast<std::chrono::nanoseconds>(now).count() << ' ' << datagram.source << ' ' << datagram.payload
            << '\n';
        log.flush();
    }
};

struct Exchange {
    int requests{};
    int replies{};
};

// Send numbered requests, then wait for the expected number of replies.
void client(const UdpSocket &socket, std::uint16_t relay, Arrivals &arrivals, const Exchange &exchange) {
    for (int i = 1; i <= exchange.requests; ++i) {
        socket.send(relay, "request-" + std::to_string(i));
    }
    for (int received = 0; received != exchange.replies;) {
        if (const auto datagram = socket.receive(100ms)) {
            arrivals.add(*datagram);
            ++received;
        }
    }
}

// Reply to each request's source until the test creates the stop file.
void server(const UdpSocket &socket, Arrivals &arrivals, const fs::path &stop) {
    while (!fs::exists(stop)) {
        if (const auto datagram = socket.receive(20ms)) {
            arrivals.add(*datagram);
            socket.send(datagram->source, "reply-to-" + datagram->payload);
        }
    }
}
} // namespace

int main(int argc, char **argv) {
    try {
        const std::string role      = argc > 1 ? argv[1] : "";
        const fs::path    directory = argc > 2 ? argv[2] : "";
        const auto        relay     = static_cast<std::uint16_t>(argc > 3 ? std::stoi(argv[3]) : 0);
        if (role == "silent") {
            std::this_thread::sleep_for(60s);
            return 0;
        }

        // Publish the complete port before the marker that announces it.
        const UdpSocket socket;
        std::ofstream(directory / (role + ".port")) << socket.port() << '\n';
        std::ofstream(directory / (role + ".ready")).close();

        Arrivals arrivals{.log = std::ofstream(directory / (role + ".log"))};
        if (role == "client" && argc > 5) {
            client(socket, relay, arrivals, {.requests = std::stoi(argv[4]), .replies = std::stoi(argv[5])});
        } else if (role == "server") {
            server(socket, arrivals, directory / "server.stop");
        } else if (role == "crashing") {
            while (!socket.receive(100ms)) {}
            return 23;
        } else if (role == "stubborn") {
            // Ignore the stop file, so only forced cleanup can end this.
            std::this_thread::sleep_for(60s);
        } else {
            std::cerr << "unknown peer role: " << role << '\n';
            return 2;
        }
        return 0;
    } catch (const std::exception &failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}
