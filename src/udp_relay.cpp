#include "gentest/udp_relay.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// clang-format off
#include <winsock2.h>
#include <mswsock.h>
// clang-format on
#else
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "udp_lane.h"

#include <algorithm>
#include <array>
#include <concepts>
#include <mutex>
#include <new>
#include <stdexcept>
#include <thread>
#include <utility>

namespace gentest {
namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

#ifdef _WIN32
using Native = SOCKET;
using Length = int;
using Size   = int;

// Balance WSAStartup for as long as the relay owns sockets.
struct Network {
    Network() {
        WSADATA data;
        if (const int error = ::WSAStartup(MAKEWORD(2, 2), &data)) {
            throw std::system_error(error, std::system_category(), "start Winsock");
        }
    }
    ~Network() { ::WSACleanup(); }
    Network(const Network &)            = delete;
    Network &operator=(const Network &) = delete;
};

auto lastError() -> std::error_code { return {::WSAGetLastError(), std::system_category()}; }
auto wouldBlock(const std::error_code &error) -> bool { return error.value() == WSAEWOULDBLOCK || error.value() == WSAEINTR; }
void closeNative(Native socket) { ::closesocket(socket); }

// Child processes must not keep the relay's ports open.
auto openNative() -> Native {
    return ::WSASocketW(AF_INET, SOCK_DGRAM, IPPROTO_UDP, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
}
auto configure(Native socket) -> bool {
    // By default a datagram to a closed port makes a later receive fail. Turn
    // that off so a peer's exit looks the same on every platform.
    BOOL   report    = FALSE;
    DWORD  bytes     = 0;
    u_long immediate = 1;
    for (const DWORD option : {SIO_UDP_CONNRESET, SIO_UDP_NETRESET}) {
        if (::WSAIoctl(socket, option, &report, sizeof(report), nullptr, 0, &bytes, nullptr, nullptr) != 0) {
            return false;
        }
    }
    return ::ioctlsocket(socket, FIONBIO, &immediate) == 0;
}
#else
using Native = int;
using Length = socklen_t;
using Size   = std::size_t;
struct Network {};

constexpr Native INVALID_SOCKET = -1;

auto lastError() -> std::error_code { return {errno, std::generic_category()}; }
auto wouldBlock(const std::error_code &error) -> bool {
    return error == std::errc::operation_would_block || error == std::errc::resource_unavailable_try_again ||
           error == std::errc::interrupted;
}
void closeNative(Native socket) { ::close(socket); }

// Child processes must not keep the relay's ports open.
auto openNative() -> Native {
#ifdef SOCK_CLOEXEC
    return ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
#else
    return ::socket(AF_INET, SOCK_DGRAM, 0);
#endif
}
auto configure(Native socket) -> bool { return ::fcntl(socket, F_SETFD, FD_CLOEXEC) == 0 && ::fcntl(socket, F_SETFL, O_NONBLOCK) == 0; }
#endif

auto samePeer(const sockaddr_in &left, const sockaddr_in &right) -> bool {
    return left.sin_port == right.sin_port && left.sin_addr.s_addr == right.sin_addr.s_addr;
}

auto loopback(std::uint16_t port) -> sockaddr_in {
    sockaddr_in address{};
    address.sin_family      = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port        = htons(port);
    return address;
}

// A non-blocking UDP socket on an unused loopback port.
class Socket {
  public:
    Socket() : native_(openNative()) {
        // Large enough for any datagram on macOS, and for a burst on Windows.
        const int  buffer  = 1024 * 1024;
        const auto option  = reinterpret_cast<const char *>(&buffer);
        auto       address = loopback(0);
        auto       length  = static_cast<Length>(sizeof(address));
        if (native_ == INVALID_SOCKET || !configure(native_) || ::setsockopt(native_, SOL_SOCKET, SO_RCVBUF, option, sizeof(buffer)) != 0 ||
            ::setsockopt(native_, SOL_SOCKET, SO_SNDBUF, option, sizeof(buffer)) != 0 ||
            ::bind(native_, reinterpret_cast<const sockaddr *>(&address), length) != 0 ||
            ::getsockname(native_, reinterpret_cast<sockaddr *>(&address), &length) != 0) {
            const auto error = lastError();
            close();
            throw std::system_error(error, "open UDP relay socket");
        }
        port_ = ntohs(address.sin_port);
    }
    ~Socket() { close(); }
    Socket(const Socket &)            = delete;
    Socket &operator=(const Socket &) = delete;

    void close() noexcept {
        if (native_ != INVALID_SOCKET) {
            closeNative(std::exchange(native_, INVALID_SOCKET));
        }
    }

    [[nodiscard]] auto native() const -> Native { return native_; }
    [[nodiscard]] auto port() const -> std::uint16_t { return port_; }

    [[nodiscard]] auto send(std::string_view payload, const sockaddr_in &peer) const -> std::error_code {
        const auto size = ::sendto(native_, payload.data(), static_cast<Size>(payload.size()), 0, reinterpret_cast<const sockaddr *>(&peer),
                                   sizeof(peer));
        return size < 0 ? lastError() : std::error_code{};
    }

    // Returns nothing if no datagram is waiting. Any other failure is thrown.
    [[nodiscard]] auto receive(std::vector<char> &buffer, sockaddr_in &source) const -> std::optional<std::string_view> {
        auto       length = static_cast<Length>(sizeof(source));
        const auto size =
            ::recvfrom(native_, buffer.data(), static_cast<Size>(buffer.size()), 0, reinterpret_cast<sockaddr *>(&source), &length);
        if (size >= 0) {
            return std::string_view(buffer.data(), static_cast<std::size_t>(size));
        }
        const auto error = lastError();
        if (!wouldBlock(error)) {
            throw std::system_error(error, "receive UDP relay datagram");
        }
        return std::nullopt;
    }

  private:
    Native        native_;
    std::uint16_t port_{};
};

// Sleep until either socket is readable. Readiness only ends the sleep: the
// caller always tries both sockets, because a broken one may not report itself.
void wait(const Socket &left, const Socket &right, std::chrono::milliseconds timeout) {
#ifdef _WIN32
    std::array<WSAPOLLFD, 2> pending{{{left.native(), POLLRDNORM, 0}, {right.native(), POLLRDNORM, 0}}};
    const int                result = ::WSAPoll(pending.data(), static_cast<ULONG>(pending.size()), static_cast<INT>(timeout.count()));
#else
    std::array<pollfd, 2> pending{
        {{.fd = left.native(), .events = POLLIN, .revents = 0}, {.fd = right.native(), .events = POLLIN, .revents = 0}}};
    const int result = ::poll(pending.data(), pending.size(), static_cast<int>(timeout.count()));
#endif
    if (result < 0) {
        if (const auto error = lastError(); !wouldBlock(error)) {
            throw std::system_error(error, "poll UDP relay sockets");
        }
    }
}
} // namespace

struct UdpRelay::State {
    Network network;
    Socket  left, right;

    mutable std::mutex mutex;
    detail::UdpLane    leftToRight, rightToLeft;
    std::error_code    error;

    bool        stopping{};
    std::thread worker;

    State(UdpPolicy toRight, UdpPolicy toLeft) : leftToRight(std::move(toRight)), rightToLeft(std::move(toLeft)) {}
    ~State() { stop(); }
    State(const State &)            = delete;
    State &operator=(const State &) = delete;

    void start(std::optional<std::uint16_t> leftProgram, std::uint16_t rightProgram) {
        for (const auto program : {leftProgram.value_or(rightProgram), rightProgram}) {
            if (program == 0 || program == left.port() || program == right.port()) {
                throw std::invalid_argument("UDP programs need bound ports other than the relay's");
            }
        }
        if (worker.joinable() || stopping) {
            throw std::logic_error("UDP relay was already started or stopped");
        }
        const auto fixedLeft = leftProgram ? std::optional(loopback(*leftProgram)) : std::nullopt;
        worker               = std::thread([this, fixedLeft, rightPeer = loopback(rightProgram)] { run(fixedLeft, rightPeer); });
    }

    void stop() {
        {
            // Sends hold the same lock, so nothing leaves after this.
            const std::scoped_lock lock(mutex);
            stopping = true;
            leftToRight.discard();
            rightToLeft.discard();
        }
        if (worker.joinable()) {
            worker.join();
        }
        left.close();
        right.close();
    }

    // Without a fixed left peer, the latest sender on the left takes that role.
    void run(const std::optional<sockaddr_in> &fixedLeft, const sockaddr_in &rightPeer) {
        auto       leftPeer = fixedLeft;
        const auto fromLeft = [&](const sockaddr_in &source) {
            if (fixedLeft) {
                return samePeer(source, *fixedLeft);
            }
            if (samePeer(source, rightPeer)) {
                return false;
            }
            leftPeer = source;
            return true;
        };
        const auto fromRight = [&](const sockaddr_in &source) { return samePeer(source, rightPeer); };

        // A reply belongs to the left program at the time it arrives, however
        // late the policy sends it.
        const auto toRight = [&]() -> detail::UdpLane::Send {
            return [this, rightPeer](std::string_view payload) { return right.send(payload, rightPeer); };
        };
        const auto toLeft = [&]() -> detail::UdpLane::Send {
            return [this, leftPeer](std::string_view payload) {
                return leftPeer ? left.send(payload, *leftPeer) : std::make_error_code(std::errc::destination_address_required);
            };
        };

        try {
            std::vector<char> buffer(65536);
            do {
                wait(left, right, timeToNext());
            } while (forward(leftToRight, left, fromLeft, toRight, buffer) && forward(rightToLeft, right, fromRight, toLeft, buffer));
        } catch (const std::system_error &failure) { fail(failure.code()); } catch (const std::bad_alloc &) {
            fail(std::make_error_code(std::errc::not_enough_memory));
        }
    }

  private:
    void fail(std::error_code reason) {
        const std::scoped_lock lock(mutex);
        error = reason;
        leftToRight.discard();
        rightToLeft.discard();
    }

    // Stop requests don't interrupt the wait, so keep it short.
    auto timeToNext() const -> std::chrono::milliseconds {
        const std::scoped_lock lock(mutex);
        auto                   wake = Clock::now() + 10ms;
        for (const auto *lane : {&leftToRight, &rightToLeft}) {
            wake = std::min(wake, lane->next().value_or(wake));
        }
        return std::max(std::chrono::ceil<std::chrono::milliseconds>(wake - Clock::now()), 0ms);
    }

    // Returns false once the relay is stopping.
    auto forward(detail::UdpLane &lane, const Socket &input, const std::predicate<const sockaddr_in &> auto &expected,
                 const std::invocable auto &sender, std::vector<char> &buffer) -> bool {
        // Take a bounded batch so a busy side can't starve the other one.
        for (unsigned i = 0; i != 64; ++i) {
            sockaddr_in source{};
            const auto  payload = input.receive(buffer, source);
            if (!payload) {
                break;
            }
            const bool known   = expected(source);
            const bool matched = known && matches(lane, *payload);

            // Send and count under one lock, so a datagram that a peer has
            // received is already visible in status().
            const std::scoped_lock lock(mutex);
            if (!known) {
                lane.unexpected();
            } else if (stopping) {
                lane.abandon();
            } else {
                lane.arrive(*payload, matched, Clock::now(), sender());
            }
            if (stopping) {
                return false;
            }
        }

        const std::scoped_lock lock(mutex);
        if (stopping) {
            return false;
        }
        lane.release(Clock::now());
        return true;
    }

    // The test may hold a lock that its function needs while it calls status(),
    // so don't hold the relay's lock here.
    auto matches(detail::UdpLane &lane, std::string_view payload) -> bool {
        try {
            return lane.matches(payload);
        } catch (...) {
            const std::scoped_lock lock(mutex);
            lane.abandon();
            throw std::system_error(std::make_error_code(std::errc::operation_canceled), "match UDP packet");
        }
    }
};

UdpRelay::UdpRelay(UdpPolicy leftToRight, UdpPolicy rightToLeft)
    : state_(std::make_unique<State>(std::move(leftToRight), std::move(rightToLeft))) {}
UdpRelay::~UdpRelay() = default;

auto UdpRelay::leftPort() const noexcept -> std::uint16_t { return state_->left.port(); }
auto UdpRelay::rightPort() const noexcept -> std::uint16_t { return state_->right.port(); }

void UdpRelay::start(std::uint16_t rightProgram) { state_->start(std::nullopt, rightProgram); }
void UdpRelay::start(std::uint16_t leftProgram, std::uint16_t rightProgram) { state_->start(leftProgram, rightProgram); }

auto UdpRelay::status() const -> UdpRelayStatus {
    const std::scoped_lock lock(state_->mutex);
    return {.leftToRight = state_->leftToRight.counters(), .rightToLeft = state_->rightToLeft.counters(), .error = state_->error};
}

auto UdpRelay::stop() -> UdpRelayStatus {
    state_->stop();
    return status();
}

} // namespace gentest
