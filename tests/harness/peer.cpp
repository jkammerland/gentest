#include "gentest/harness_client.h"

#include <arpa/inet.h>
#include <array>
#include <csignal>
#include <cstring>
#include <iostream>
#include <netdb.h>
#include <optional>
#include <poll.h>
#include <sstream>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

using namespace gentest::harness;
using namespace std::chrono_literals;

namespace {
void require(bool success, const char *operation) {
    if (!success) {
        throw std::runtime_error(operation);
    }
}

auto clockReading() -> std::string { return std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()); }

// A UDP socket on port 5000 of every local IPv4 or IPv6 address.
class Udp {
  public:
    explicit Udp(int family) : family_(family), socket_(::socket(family, SOCK_DGRAM | SOCK_CLOEXEC, 0)) {
        // Send with a known hop limit and report the one that arrives, so a
        // test can count the routers a datagram passed.
        const int hops = 64, report = 1;
        const int level = family == AF_INET6 ? IPPROTO_IPV6 : IPPROTO_IP;
        require(socket_ >= 0 && ::setsockopt(socket_, level, family == AF_INET6 ? IPV6_UNICAST_HOPS : IP_TTL, &hops, sizeof(hops)) == 0 &&
                    ::setsockopt(socket_, level, family == AF_INET6 ? IPV6_RECVHOPLIMIT : IP_RECVTTL, &report, sizeof(report)) == 0,
                "UDP socket failed");

        const auto local = endpoint(family == AF_INET6 ? "::" : "0.0.0.0", 5000);
        require(::bind(socket_, reinterpret_cast<const sockaddr *>(&local), sizeof(local)) == 0, "UDP bind failed");
    }
    ~Udp() { ::close(socket_); }
    Udp(const Udp &)            = delete;
    Udp &operator=(const Udp &) = delete;

    // The command is "address port payload". Returns the time just before the send.
    auto send(const std::string &command) const -> std::string {
        std::istringstream input(command);
        std::string        address, payload;
        std::uint16_t      port{};
        input >> address >> port >> payload;

        const auto remote = endpoint(address, port);
        auto       before = clockReading();
        require(::sendto(socket_, payload.data(), payload.size(), 0, reinterpret_cast<const sockaddr *>(&remote), sizeof(remote)) ==
                    static_cast<ssize_t>(payload.size()),
                "UDP send failed");
        return before;
    }

    // Returns "address port payload", or "none". An observation starts with the
    // arrival time and the received hop limit.
    auto receive(std::chrono::milliseconds timeout, bool observe) const -> std::string {
        pollfd     pending{.fd = socket_, .events = POLLIN, .revents = 0};
        const auto rc      = ::poll(&pending, 1, static_cast<int>(timeout.count()));
        const auto arrival = clockReading();
        require(rc >= 0, "UDP poll failed");
        if (rc == 0) {
            return "none";
        }

        std::array<char, 1024>                                     bytes{};
        alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(int))> control{};
        sockaddr_storage                                           remote{};
        iovec                                                      data{.iov_base = bytes.data(), .iov_len = bytes.size()};
        msghdr                                                     message{};
        message.msg_name       = &remote;
        message.msg_namelen    = sizeof(remote);
        message.msg_iov        = &data;
        message.msg_iovlen     = 1;
        message.msg_control    = control.data();
        message.msg_controllen = control.size();
        const auto count       = ::recvmsg(socket_, &message, 0);
        require(count >= 0, "UDP receive failed");

        std::array<char, NI_MAXHOST> address{};
        std::array<char, NI_MAXSERV> port{};
        require(::getnameinfo(reinterpret_cast<const sockaddr *>(&remote), message.msg_namelen, address.data(), address.size(), port.data(),
                              port.size(), NI_NUMERICHOST | NI_NUMERICSERV) == 0,
                "UDP source is unreadable");
        auto datagram = std::string(address.data()) + " " + port.data() + " " + std::string(bytes.data(), static_cast<std::size_t>(count));
        if (!observe) {
            return datagram;
        }

        const auto *header = CMSG_FIRSTHDR(&message);
        require(header != nullptr && header->cmsg_type == (family_ == AF_INET6 ? IPV6_HOPLIMIT : IP_TTL), "hop limit is missing");
        int hops{};
        std::memcpy(&hops, CMSG_DATA(header), sizeof(hops));
        return arrival + " " + std::to_string(hops) + " " + datagram;
    }

  private:
    auto endpoint(const std::string &address, std::uint16_t port) const -> sockaddr_storage {
        sockaddr_storage result{};
        result.ss_family = static_cast<sa_family_t>(family_);
        void *target{};
        if (family_ == AF_INET6) {
            auto &ipv6     = reinterpret_cast<sockaddr_in6 &>(result);
            ipv6.sin6_port = htons(port);
            target         = &ipv6.sin6_addr;
        } else {
            auto &ipv4    = reinterpret_cast<sockaddr_in &>(result);
            ipv4.sin_port = htons(port);
            target        = &ipv4.sin_addr;
        }
        require(::inet_pton(family_, address.c_str(), target) == 1, "invalid UDP address");
        return result;
    }

    int family_, socket_;
};
} // namespace

int main(int argc, char **argv) {
    try {
        auto              channel = Channel::fromEnvironment();
        const std::string mode    = argc > 1 ? argv[1] : "echo";
        if (mode == "signal_mask") {
            sigset_t mask{};
            if (::sigprocmask(SIG_SETMASK, nullptr, &mask) != 0) {
                throw std::runtime_error("read inherited signal mask");
            }
            channel.send(
                {.tag = 1, .payload = std::to_string(::sigismember(&mask, SIGTERM)) + " " + std::to_string(::sigismember(&mask, SIGINT))});
            for (;;) {
                ::pause();
            }
        }

        if (mode == "exit_messages") {
            channel.send({.tag = 1, .payload = "first"});
            channel.send({.tag = 2, .payload = "last"});
            return 0;
        }
        if (mode == "output") {
            std::cout << std::string(100000, 'o') << "stdout tail\n";
            std::cerr << std::string(100000, 'e') << "stderr tail\n";
            return 0;
        }
        if (mode == "fork") {
            if (::signal(SIGTERM, SIG_IGN) == SIG_ERR) {
                throw std::runtime_error("ignore TERM failed");
            }
            const auto child = ::fork();
            if (child < 0) {
                throw std::runtime_error("fork failed");
            }
            if (child == 0) {
                for (;;) {
                    ::pause();
                }
            }
            struct stat info{};
            if (::stat("/proc/self/ns/pid", &info) != 0) {
                throw std::runtime_error("namespace stat failed");
            }
            channel.send({.tag = 1, .payload = std::to_string(info.st_ino)});
            for (;;) {
                ::pause();
            }
        }
        std::optional<Udp> udp;
        if (mode == "udp" || mode == "udp6") {
            udp.emplace(mode == "udp6" ? AF_INET6 : AF_INET);
        }
        channel.send({.tag = 1, .payload = "ready"});
        for (;;) {
            auto message = channel.receive(std::chrono::steady_clock::now() + 30s);
            if (message.tag == 9) {
                return 0;
            }
            if (mode == "crash") {
                return 23;
            }
            if (udp && message.tag == 2) {
                channel.send({.tag = 2, .payload = udp->send(message.payload)});
            } else if (udp && message.tag == 3) {
                channel.send({.tag = 3, .payload = udp->receive(300ms, false)});
            } else if (udp && message.tag == 4) {
                channel.send({.tag = 4, .payload = udp->receive(5s, true)});
            } else {
                channel.send(message);
            }
        }
    } catch (const std::exception &failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}
