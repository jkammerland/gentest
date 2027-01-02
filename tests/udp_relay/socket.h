#pragma once

// A blocking UDP socket for the tests and their peer programs. It shares no
// code with the relay, so it observes the relay independently.

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#else
#include <cerrno>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace udp_relay_tests {
#ifdef _WIN32
using NativeSocket                   = SOCKET;
using SocketLength                   = int;
constexpr NativeSocket invalidSocket = INVALID_SOCKET;
inline auto            socketError() -> int { return ::WSAGetLastError(); }
#else
using NativeSocket                   = int;
using SocketLength                   = socklen_t;
constexpr NativeSocket invalidSocket = -1;
inline auto            socketError() -> int { return errno; }
#endif

inline auto loopbackAddress(std::uint16_t port) -> sockaddr_in {
    sockaddr_in address{};
    address.sin_family      = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port        = htons(port);
    return address;
}

struct Datagram {
    std::uint16_t source{};
    std::string   payload;
};

class UdpSocket {
  public:
    // Port zero selects an unused port.
    explicit UdpSocket(std::uint16_t port = 0) {
#ifdef _WIN32
        WSADATA data;
        if (const int error = ::WSAStartup(MAKEWORD(2, 2), &data)) {
            throw std::system_error(error, std::system_category(), "start Winsock");
        }
#endif
        native_ = ::socket(AF_INET, SOCK_DGRAM, 0);
        // The macOS default rejects datagrams above 9216 bytes.
        const int buffer  = 1024 * 1024;
        auto      address = loopbackAddress(port);
        auto      length  = static_cast<SocketLength>(sizeof(address));
        if (native_ == invalidSocket ||
            ::setsockopt(native_, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char *>(&buffer), sizeof(buffer)) != 0 ||
            ::bind(native_, reinterpret_cast<const sockaddr *>(&address), length) != 0 ||
            ::getsockname(native_, reinterpret_cast<sockaddr *>(&address), &length) != 0) {
            const int error = socketError();
            close();
            throw std::system_error(error, std::system_category(), "open test socket");
        }
        port_ = ntohs(address.sin_port);
    }
    ~UdpSocket() { close(); }
    UdpSocket(const UdpSocket &)            = delete;
    UdpSocket &operator=(const UdpSocket &) = delete;

    [[nodiscard]] auto port() const -> std::uint16_t { return port_; }

    void send(std::uint16_t destination, std::string_view payload) const {
        const auto address = loopbackAddress(destination);
#ifdef _WIN32
        const auto size = static_cast<int>(payload.size());
#else
        const auto size = payload.size();
#endif
        check(::sendto(native_, payload.data(), size, 0, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) >= 0,
              "send test datagram");
    }

    // Returns nothing on timeout and throws the platform's error otherwise.
    [[nodiscard]] auto receive(std::chrono::milliseconds timeout) const -> std::optional<Datagram> {
#ifdef _WIN32
        WSAPOLLFD pending{native_, POLLRDNORM, 0};
        const int ready = ::WSAPoll(&pending, 1, static_cast<INT>(timeout.count()));
#else
        pollfd    pending{.fd = native_, .events = POLLIN, .revents = 0};
        const int ready = ::poll(&pending, 1, static_cast<int>(timeout.count()));
#endif
        check(ready >= 0, "poll test socket");
        if (ready == 0) {
            return std::nullopt;
        }

        std::vector<char> buffer(65536);
        sockaddr_in       source{};
        auto              length = static_cast<SocketLength>(sizeof(source));
#ifdef _WIN32
        const auto capacity = static_cast<int>(buffer.size());
#else
        const auto capacity = buffer.size();
#endif
        const auto size = ::recvfrom(native_, buffer.data(), capacity, 0, reinterpret_cast<sockaddr *>(&source), &length);
        check(size >= 0, "receive test datagram");
        return Datagram{.source = ntohs(source.sin_port), .payload = std::string(buffer.data(), static_cast<std::size_t>(size))};
    }

  private:
    void close() const {
#ifdef _WIN32
        ::closesocket(native_);
        ::WSACleanup();
#else
        ::close(native_);
#endif
    }
    static void check(bool success, const char *operation) {
        if (!success) {
            throw std::system_error(socketError(), std::system_category(), operation);
        }
    }

    NativeSocket  native_{};
    std::uint16_t port_{};
};
} // namespace udp_relay_tests
