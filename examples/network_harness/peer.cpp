// A UDP server that echoes every packet, and a client that asks it for an echo.
#include "gentest/harness_client.h"

#include <arpa/inet.h>
#include <array>
#include <chrono>
#include <cstdio>
#include <exception>
#include <netinet/in.h>
#include <stdexcept>
#include <string_view>
#include <sys/socket.h>

namespace {
using namespace std::chrono_literals;
constexpr std::uint16_t port = 5000;

auto udpSocket() -> int {
    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        throw std::runtime_error("socket failed");
    }
    return fd;
}

void serve(gentest::harness::Channel &channel) {
    const int   fd = udpSocket();
    sockaddr_in address{.sin_family = AF_INET, .sin_port = htons(port), .sin_addr = {.s_addr = htonl(INADDR_ANY)}, .sin_zero = {}};
    if (::bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0) {
        throw std::runtime_error("bind failed");
    }
    channel.send({.payload = "ready"});

    // The session ends this program.
    std::array<char, 64> packet{};
    for (;;) {
        socklen_t  length = sizeof(address);
        const auto size   = ::recvfrom(fd, packet.data(), packet.size(), 0, reinterpret_cast<sockaddr *>(&address), &length);
        if (size >= 0) {
            ::sendto(fd, packet.data(), static_cast<std::size_t>(size), 0, reinterpret_cast<sockaddr *>(&address), length);
        }
    }
}

void ask(gentest::harness::Channel &channel, const char *server) {
    const int   fd = udpSocket();
    sockaddr_in address{.sin_family = AF_INET, .sin_port = htons(port), .sin_addr = {}, .sin_zero = {}};
    timeval     timeout{.tv_sec = 0, .tv_usec = 500'000};
    if (::inet_pton(AF_INET, server, &address.sin_addr) != 1 || ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0 ||
        ::connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0) {
        throw std::runtime_error("cannot reach the server");
    }

    while (channel.receive(std::chrono::steady_clock::now() + 20s).payload == "ping") {
        std::array<char, 64> answer{};
        const bool           answered = ::send(fd, "ping", 4, 0) == 4 && ::recv(fd, answer.data(), answer.size(), 0) == 4;
        channel.send({.payload = answered ? "answered" : "no answer"});
    }
}
} // namespace

int main(int argc, char **argv) {
    try {
        auto channel = gentest::harness::Channel::fromEnvironment();
        if (argc == 3 && std::string_view(argv[1]) == "client") {
            ask(channel, argv[2]);
        } else {
            serve(channel);
        }
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
