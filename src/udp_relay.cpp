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
#include <condition_variable>
#include <deque>
#include <map>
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

#ifdef _WIN32
using PollEntry           = WSAPOLLFD;
constexpr short readEvent = POLLRDNORM;
#else
using PollEntry           = pollfd;
constexpr short readEvent = POLLIN;
#endif

// Readiness only ends the wait. Try every socket, since a broken one may
// not report itself.
void wait(std::vector<PollEntry> &pending, std::chrono::milliseconds timeout) {
#ifdef _WIN32
    const int result = ::WSAPoll(pending.data(), static_cast<ULONG>(pending.size()), static_cast<INT>(timeout.count()));
#else
    const int result = ::poll(pending.data(), static_cast<nfds_t>(pending.size()), static_cast<int>(timeout.count()));
#endif
    if (result < 0) {
        if (const auto error = lastError(); !wouldBlock(error)) {
            throw std::system_error(error, "poll UDP relay sockets");
        }
    }
}

// A program sends to the destination's proxy and sees the source's proxy
// as its return address. Only UdpRelay can learn a program as packets arrive.
struct Peer {
    Socket                     proxy;
    std::optional<sockaddr_in> program;

    auto programPort() const -> std::uint16_t { return program ? ntohs(program->sin_port) : 0; }
};

struct Link {
    Peer           &from;
    Peer           &to;
    detail::UdpLane lane;
    bool            blocked{};
    std::uint64_t   cuts{};

    // Keep a delayed reply addressed to the program current when it arrived.
    auto sender() -> detail::UdpLane::Send {
        try {
            return [&socket = from.proxy, target = to.program](std::string_view payload) {
                return target ? socket.send(payload, *target) : std::make_error_code(std::errc::destination_address_required);
            };
        } catch (const std::bad_alloc &) {
            // The packet was read but has not entered the lane yet.
            lane.abandon();
            throw;
        }
    }
};

// Both APIs use one worker and the same scheduling and accounting. Only
// source validation and the choice of a link differ.
struct RelayWorker {
    Network network;
    // Adding peers or links never invalidates references held by other links.
    std::deque<Peer>        peers;
    std::deque<Link>        links;
    std::mutex              mutex;
    std::error_code         error;
    bool                    stopping{};
    std::thread             worker;
    std::condition_variable changed;
    std::uint64_t           revision{};

    void notify() {
        ++revision;
        changed.notify_all();
    }

    auto waitUntil(Clock::time_point deadline, const auto &condition, const auto &snapshot) -> bool {
        std::unique_lock lock(mutex);
        for (;;) {
            const auto observed = revision;
            const bool terminal = stopping || error;
            const auto current  = snapshot();
            lock.unlock();

            // The predicate may inspect the relay itself. A change during the
            // call must wake this waiter even if the notification has passed.
            if (condition(current)) {
                return true;
            }
            if (terminal || Clock::now() >= deadline) {
                return false;
            }
            lock.lock();
            if (!changed.wait_until(lock, deadline, [&] { return revision != observed; }) || Clock::now() >= deadline) {
                return false;
            }
        }
    }

    void requireConfiguring() const {
        if (worker.joinable() || stopping) {
            throw std::logic_error("UDP relay was already started or stopped");
        }
    }

    void start(auto route) {
        worker = std::thread([this, route = std::move(route)] {
            try {
                std::vector<char>      buffer(65536);
                std::vector<PollEntry> pending;
                pending.reserve(peers.size());
                for (const auto &peer : peers) {
                    pending.push_back({.fd = peer.proxy.native(), .events = readEvent, .revents = 0});
                }

                for (;;) {
                    wait(pending, timeToNext());
                    for (auto &peer : peers) {
                        if (!forward(peer, route, buffer)) {
                            return;
                        }
                    }

                    const std::scoped_lock lock(mutex);
                    const auto             now = Clock::now();
                    for (auto &link : links) {
                        if (link.lane.release(now)) {
                            notify();
                        }
                    }
                }
            } catch (const std::system_error &failure) { fail(failure.code()); } catch (const std::bad_alloc &) {
                fail(std::make_error_code(std::errc::not_enough_memory));
            }
        });
    }

    void stop() {
        {
            // Sends hold the same lock, so nothing leaves after this.
            const std::scoped_lock lock(mutex);
            stopping = true;
            discard();
            notify();
        }
        if (worker.joinable()) {
            worker.join();
        }
        for (auto &peer : peers) {
            peer.proxy.close();
        }
    }

  private:
    void discard() {
        for (auto &link : links) {
            link.lane.discard();
        }
    }

    void fail(std::error_code reason) {
        const std::scoped_lock lock(mutex);
        error = reason;
        discard();
        notify();
    }

    // Stop requests don't interrupt the wait, so keep it short.
    auto timeToNext() -> std::chrono::milliseconds {
        const std::scoped_lock lock(mutex);
        auto                   wake = Clock::now() + 10ms;
        for (const auto &link : links) {
            wake = std::min(wake, link.lane.next().value_or(wake));
        }
        return std::max(std::chrono::ceil<std::chrono::milliseconds>(wake - Clock::now()), 0ms);
    }

    auto forward(Peer &peer, const auto &route, std::vector<char> &buffer) -> bool {
        // Bound each batch so a busy sender cannot starve the other peers.
        for (unsigned i = 0; i != 64; ++i) {
            // A replaced matcher's captures must be destroyed outside the lock.
            std::shared_ptr<detail::UdpLane::Rules> rules;
            std::unique_lock                        lock(mutex);
            if (stopping) {
                return false;
            }
            sockaddr_in source{};
            const auto  payload = peer.proxy.receive(buffer, source);
            if (!payload) {
                break;
            }
            auto *link = route(peer, source);
            if (!link) {
                notify();
                continue;
            }
            if (link->blocked) {
                link->lane.drop();
                notify();
                continue;
            }

            // The test can replace the policy or cut and restore the link
            // while its matcher is running. Keep the rules from the read.
            const auto cuts = link->cuts;
            rules           = link->lane.rules();
            bool matched    = true;
            if (rules->match) {
                lock.unlock();
                try {
                    matched = rules->match(*payload);
                } catch (...) {
                    lock.lock();
                    link->lane.abandon();
                    throw std::system_error(std::make_error_code(std::errc::operation_canceled), "match UDP packet");
                }
                lock.lock();
            }

            // Send and count together so the recipient sees an up-to-date status.
            // A cut during match took effect before any subsequent stop.
            if (link->cuts != cuts) {
                link->lane.drop();
            } else if (stopping) {
                link->lane.abandon();
            } else {
                link->lane.arrive(*rules, *payload, matched, Clock::now(), link->sender());
            }
            notify();
        }
        return true;
    }
};
} // namespace

struct UdpRelay::State {
    RelayWorker relay;
    Peer       &right = relay.peers.emplace_back();
    Peer       &left  = relay.peers.emplace_back();
    Link       &leftToRight;
    Link       &rightToLeft;

    State(UdpPolicy toRight, UdpPolicy toLeft)
        : leftToRight(relay.links.emplace_back(Link{.from = left, .to = right, .lane = detail::UdpLane(std::move(toRight))})),
          rightToLeft(relay.links.emplace_back(Link{.from = right, .to = left, .lane = detail::UdpLane(std::move(toLeft))})) {}
    ~State() { relay.stop(); }
    State(const State &)            = delete;
    State &operator=(const State &) = delete;

    void start(std::optional<std::uint16_t> leftProgram, std::uint16_t rightProgram) {
        for (const auto program : {leftProgram.value_or(rightProgram), rightProgram}) {
            if (program == 0 || program == left.proxy.port() || program == right.proxy.port()) {
                throw std::invalid_argument("UDP programs need bound ports other than the relay's");
            }
        }
        relay.requireConfiguring();
        left.program  = leftProgram ? std::optional(loopback(*leftProgram)) : std::nullopt;
        right.program = loopback(rightProgram);

        relay.start([this, learn = !leftProgram](Peer &target, const sockaddr_in &source) -> Link * {
            if (&target == &right && learn && !samePeer(source, *right.program)) {
                left.program = source;
                return &leftToRight;
            }
            auto &link = &target == &right ? leftToRight : rightToLeft;
            if (link.from.program && samePeer(source, *link.from.program)) {
                return &link;
            }
            link.lane.unexpected();
            return nullptr;
        });
    }

    auto snapshot() const -> UdpRelayStatus {
        return {.leftToRight = leftToRight.lane.counters(), .rightToLeft = rightToLeft.lane.counters(), .error = relay.error};
    }
};

UdpRelay::UdpRelay(UdpPolicy leftToRight, UdpPolicy rightToLeft)
    : state_(std::make_unique<State>(std::move(leftToRight), std::move(rightToLeft))) {}
UdpRelay::~UdpRelay() = default;

// The port used by the left program is the right program's proxy and vice versa.
auto UdpRelay::leftPort() const noexcept -> std::uint16_t { return state_->right.proxy.port(); }
auto UdpRelay::rightPort() const noexcept -> std::uint16_t { return state_->left.proxy.port(); }

void UdpRelay::start(std::uint16_t rightProgram) { state_->start(std::nullopt, rightProgram); }
void UdpRelay::start(std::uint16_t leftProgram, std::uint16_t rightProgram) { state_->start(leftProgram, rightProgram); }

auto UdpRelay::status() const -> UdpRelayStatus {
    const std::scoped_lock lock(state_->relay.mutex);
    return state_->snapshot();
}

auto UdpRelay::waitUntil(Clock::time_point deadline, const std::function<bool(const UdpRelayStatus &)> &condition) const -> bool {
    return state_->relay.waitUntil(deadline, condition, [this] { return state_->snapshot(); });
}

auto UdpRelay::stop() -> UdpRelayStatus {
    state_->relay.stop();
    return status();
}

struct UdpNetwork::State {
    RelayWorker   relay;
    std::uint64_t unexpected{};

    State() = default;
    ~State() { relay.stop(); }
    State(const State &)            = delete;
    State &operator=(const State &) = delete;

    auto peer(std::uint16_t port) -> Peer & {
        for (auto &entry : relay.peers) {
            if (entry.proxy.port() == port) {
                return entry;
            }
        }
        throw std::invalid_argument("unknown UDP peer port");
    }

    auto findLink(std::uint16_t from, std::uint16_t to) -> Link * {
        for (auto &entry : relay.links) {
            if (entry.from.proxy.port() == from && entry.to.proxy.port() == to) {
                return &entry;
            }
        }
        return nullptr;
    }

    auto requireLink(std::uint16_t from, std::uint16_t to) -> Link & {
        if (auto *link = findLink(from, to)) {
            return *link;
        }
        throw std::invalid_argument("unknown UDP link");
    }

    auto snapshot() const -> UdpNetworkStatus {
        UdpNetworkStatus result;
        result.unexpected = unexpected;
        result.error      = relay.error;
        result.links.reserve(relay.links.size());
        for (const auto &link : relay.links) {
            result.links.push_back(
                {.from = link.from.proxy.port(), .to = link.to.proxy.port(), .blocked = link.blocked, .counters = link.lane.counters()});
        }
        return result;
    }
};

UdpNetwork::UdpNetwork() : state_(std::make_unique<State>()) {}
UdpNetwork::~UdpNetwork() = default;

auto UdpNetwork::addPeer(std::uint16_t programPort) -> std::uint16_t {
    auto                  &relay = state_->relay;
    const std::scoped_lock lock(relay.mutex);
    relay.requireConfiguring();
    if (programPort == 0 || std::ranges::any_of(relay.peers, [programPort](const Peer &peer) {
            return programPort == peer.proxy.port() || programPort == peer.programPort();
        })) {
        throw std::invalid_argument("UDP programs need distinct bound ports other than the network's");
    }

    auto &peer      = relay.peers.emplace_back();
    peer.program    = loopback(programPort);
    const auto port = peer.proxy.port();
    if (std::ranges::any_of(relay.peers, [port](const Peer &other) { return other.programPort() == port; })) {
        relay.peers.pop_back();
        throw std::invalid_argument("a UDP program port is not bound");
    }
    return port;
}

void UdpNetwork::addLink(std::uint16_t from, std::uint16_t to, UdpPolicy policy) {
    detail::UdpLane        lane(std::move(policy));
    auto                  &relay = state_->relay;
    const std::scoped_lock lock(relay.mutex);
    relay.requireConfiguring();
    if (from == to || state_->findLink(from, to)) {
        throw std::invalid_argument("UDP links must be unique and connect distinct peers");
    }
    relay.links.push_back({.from = state_->peer(from), .to = state_->peer(to), .lane = std::move(lane)});
    relay.notify();
}

void UdpNetwork::start() {
    auto &relay = state_->relay;
    relay.requireConfiguring();
    if (relay.links.empty()) {
        throw std::logic_error("UDP network needs at least one link");
    }

    // Only the destination is a proxy on arrival. Look up the source by
    // the port its program bound on loopback.
    std::map<std::pair<std::uint16_t, std::uint16_t>, Link *> routes;
    for (auto &link : relay.links) {
        routes.emplace(std::pair{link.from.programPort(), link.to.proxy.port()}, &link);
    }
    relay.start([&unexpected = state_->unexpected, routes = std::move(routes)](const Peer &target, const sockaddr_in &source) -> Link * {
        if (source.sin_addr.s_addr == htonl(INADDR_LOOPBACK)) {
            const auto route = routes.find({ntohs(source.sin_port), target.proxy.port()});
            if (route != routes.end()) {
                return route->second;
            }
        }
        ++unexpected;
        return nullptr;
    });
}

void UdpNetwork::setBlocked(std::uint16_t from, std::uint16_t to, bool blocked) { setBlocked({{.from = from, .to = to}}, blocked); }

void UdpNetwork::setBlocked(std::span<const UdpLink> links, bool blocked) {
    std::vector<Link *> selected;
    selected.reserve(links.size());

    auto                  &relay = state_->relay;
    const std::scoped_lock lock(relay.mutex);
    if (relay.stopping) {
        throw std::logic_error("UDP network was already stopped");
    }

    // Validate the entire cut before dropping any queued packets.
    for (const auto &link : links) {
        selected.push_back(&state_->requireLink(link.from, link.to));
    }
    bool changed = false;
    for (auto *link : selected) {
        if (link->blocked == blocked) {
            continue;
        }
        if (blocked) {
            ++link->cuts;
            link->lane.dropQueued();
        }
        link->blocked = blocked;
        changed       = true;
    }
    if (changed) {
        relay.notify();
    }
}

void UdpNetwork::setPolicy(std::uint16_t from, std::uint16_t to, UdpPolicy policy) {
    // Validate before locking, and release the old matcher after unlocking.
    auto                   rules = std::make_shared<detail::UdpLane::Rules>(std::move(policy));
    const std::scoped_lock lock(state_->relay.mutex);
    if (state_->relay.stopping) {
        throw std::logic_error("UDP network was already stopped");
    }
    state_->requireLink(from, to).lane.swapRules(rules);
}

auto UdpNetwork::status() const -> UdpNetworkStatus {
    const std::scoped_lock lock(state_->relay.mutex);
    return state_->snapshot();
}

auto UdpNetwork::waitUntil(Clock::time_point deadline, const std::function<bool(const UdpNetworkStatus &)> &condition) const -> bool {
    return state_->relay.waitUntil(deadline, condition, [this] { return state_->snapshot(); });
}

auto UdpNetwork::stop() -> UdpNetworkStatus {
    state_->relay.stop();
    return status();
}

auto UdpNetworkStatus::link(std::uint16_t from, std::uint16_t to) const -> UdpCounters {
    for (const auto &entry : links) {
        if (entry.from == from && entry.to == to) {
            return entry.counters;
        }
    }
    throw std::invalid_argument("unknown UDP link");
}

auto UdpNetworkStatus::success() const noexcept -> bool {
    return !error && std::ranges::all_of(links, [](const UdpLinkStatus &entry) {
        return entry.counters.overflowed == 0 && entry.counters.sendFailed == 0;
    });
}
} // namespace gentest
