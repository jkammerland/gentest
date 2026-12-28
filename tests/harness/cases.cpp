#include "cases.hpp"

#include "gentest/test.h"
#include "harness/channel_access.h"
#include "harness/channel_layout.h"
#include "harness/process_signal.h"
#include "results.h"
#include "two_nat.h"

#include <csignal>
#include <filesystem>
#include <limits>
#include <poll.h>
#include <sstream>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <thread>
#include <tuple>
#include <unistd.h>
#include <utility>

namespace harness_tests {
using namespace gentest;
using namespace gentest::harness;
using gentest::harness::detail::ChannelAccess;
using namespace gentest::async;
using namespace std::chrono_literals;

// Using a moved-from channel is a reported mistake, and closing one does nothing.
void movedChannel() {
    auto       source = ChannelAccess::create();
    const auto kept   = std::move(source);
    const auto throws = [](auto use) {
        try {
            use();
        } catch (const std::logic_error &) { return true; }
        return false;
    };
    expect_true(kept.notificationFd() >= 0);
    // NOLINTBEGIN(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
    expect_true(throws([&] { source.send({}); }));
    expect_true(throws([&] { (void)source.trySend({}); }));
    expect_true(throws([&] { (void)source.tryReceive(); }));
    expect_true(throws([&] { (void)source.receive(std::chrono::steady_clock::now() + 1s); }));
    expect_true(throws([&] { (void)source.notificationFd(); }));
    source.close();
    // NOLINTEND(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
}

void queue() {
    auto parent = ChannelAccess::create();
    auto child  = ChannelAccess::attach(ChannelAccess::descriptors(parent));
    for (unsigned i = 0; i != Channel::capacity; ++i) {
        parent.send({.tag = i, .payload = "payload-" + std::to_string(i)});
    }
    bool full = false;
    try {
        parent.send({.tag = 99, .payload = "overflow"});
    } catch (const std::runtime_error &) { full = true; }
    expect_true(full);
    // trySend reports a full queue without queueing, then succeeds once space frees.
    expect_true(!parent.trySend({.tag = 98, .payload = "backpressure"}));
    const auto first = child.tryReceive();
    expect_true(first.has_value() && first->tag == 0U);
    expect_true(parent.trySend({.tag = Channel::capacity, .payload = "payload-" + std::to_string(Channel::capacity)}));
    for (unsigned i = 1; i != Channel::capacity + 1; ++i) {
        const auto received = child.tryReceive();
        if (!received) {
            throw std::runtime_error("queued message missing");
        }
        expect_eq(received.value().tag, i);
        expect_eq(received.value().payload, "payload-" + std::to_string(i));
    }
    expect_false(child.tryReceive().has_value());
    bool oversized = false;
    try {
        parent.send({.tag = 0, .payload = std::string(Channel::maxPayload + 1, 'x')});
    } catch (const std::length_error &) { oversized = true; }
    expect_true(oversized);
    parent.send({.tag = 4, .payload = std::string(Channel::maxPayload, 'a')});
    expect_eq(child.receive(std::chrono::steady_clock::now() + 1s).payload, std::string(Channel::maxPayload, 'a'));

    // Cancellation must leave an already queued binary payload available.
    parent.send({.tag = 5, .payload = std::string("\0x\0", 3)});
    std::stop_source stop;
    stop.request_stop();
    bool cancelled = false;
    try {
        (void)child.receive(std::chrono::steady_clock::now() + 1s, stop.get_token());
    } catch (const std::runtime_error &error) { cancelled = std::string_view(error.what()).find("cancelled") != std::string_view::npos; }
    expect_true(cancelled);
    expect_eq(child.receive(std::chrono::steady_clock::now() + 1s).payload, std::string("\0x\0", 3));

    bool expired = false;
    try {
        (void)child.receive(std::chrono::steady_clock::now());
    } catch (const std::runtime_error &error) { expired = std::string_view(error.what()).find("deadline") != std::string_view::npos; }
    expect_true(expired);

    parent.send({.tag = 6, .payload = "before close"});
    parent.send({.tag = 7, .payload = "last message"});
    child.close();
    expect_eq(child.receive(std::chrono::steady_clock::now() + 1s).payload, std::string("before close"));
    expect_eq(child.tryReceive().value().payload, std::string("last message"));
    bool eof = false;
    try {
        (void)child.tryReceive();
    } catch (const ChannelClosed &) { eof = true; }
    expect_true(eof);
    eof = false;
    try {
        (void)child.receive(std::chrono::steady_clock::now() + 1s);
    } catch (const ChannelClosed &) { eof = true; }
    expect_true(eof);

    bool closed = false;
    try {
        parent.send({.tag = 1, .payload = "closed"});
    } catch (const std::runtime_error &) { closed = true; }
    expect_true(closed);
}

void process() {
    for (unsigned run = 0; run != 8; ++run) {
        auto       parent = ChannelAccess::create();
        const auto pid    = ::fork();
        assert_true(pid >= 0, "fork failed");
        if (pid == 0) {
            try {
                auto child   = ChannelAccess::attach(ChannelAccess::descriptors(parent));
                auto message = child.receive(std::chrono::steady_clock::now() + 2s);
                child.send({.tag = message.tag + 1, .payload = message.payload + "/child"});
                ::_exit(0);
            } catch (...) { ::_exit(1); }
        }
        parent.send({.tag = run, .payload = "hello"});
        const auto message = parent.receive(std::chrono::steady_clock::now() + 2s);
        int        status{};
        expect_eq(::waitpid(pid, &status, 0), pid);
        expect_true(WIFEXITED(status) && WEXITSTATUS(status) == 0);
        expect_eq(message.tag, run + 1);
        expect_eq(message.payload, std::string("hello/child"));
    }
}

void channelOwnerDeath() {
    auto       parent = ChannelAccess::create();
    auto       child  = ChannelAccess::attach(ChannelAccess::descriptors(parent));
    const auto pid    = ::fork();
    assert_true(pid >= 0, "fork failed");
    if (pid == 0) {
        using gentest::harness::detail::Shared;
        void *memory = ::mmap(nullptr, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED, ChannelAccess::descriptors(parent)[0], 0);
        if (memory == MAP_FAILED || ::pthread_mutex_lock(&static_cast<Shared *>(memory)->queues[0].mutex) != 0) {
            ::_exit(2);
        }
        // Intentionally die while owning a process-shared mutex.
        ::_exit(0);
    }
    int status{};
    expect_eq(::waitpid(pid, &status, 0), pid);
    assert_true(WIFEXITED(status) && WEXITSTATUS(status) == 0, "owner-death setup failed");

    // Recovery and explicit closure must never disguise owner death as EOF.
    for (unsigned attempt = 0; attempt != 2; ++attempt) {
        bool died = false;
        try {
            (void)child.tryReceive();
        } catch (const ChannelClosed &) {
            throw std::runtime_error("owner death was reported as normal EOF");
        } catch (const std::runtime_error &failure) {
            died = std::string_view(failure.what()).find("owner died") != std::string_view::npos;
        }
        expect_true(died);
        parent.close();
    }
}

void channelFailures() {
    using gentest::harness::detail::Shared;
    auto  parent = ChannelAccess::create();
    auto  child  = ChannelAccess::attach(ChannelAccess::descriptors(parent));
    void *memory = ::mmap(nullptr, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED, ChannelAccess::descriptors(parent)[0], 0);
    assert_true(memory != MAP_FAILED, "map channel test layout");
    auto &queue = static_cast<Shared *>(memory)->queues[0];

    // A live mutex holder produces a lock error, independently of closure.
    assert_eq(::pthread_mutex_lock(&queue.mutex), 0);
    bool locked = false;
    try {
        (void)child.tryReceive();
    } catch (const std::system_error &error) { locked = error.code().value() == ETIMEDOUT; }
    const auto unlocked = ::pthread_mutex_unlock(&queue.mutex);
    expect_eq(unlocked, 0);
    expect_true(locked);

    // A malformed queued message remains a corruption error after close.
    parent.send({.tag = 1, .payload = "queued"});
    queue.slots[queue.head].size = Channel::maxPayload + 1;
    parent.close();
    bool corrupt = false;
    try {
        (void)child.tryReceive();
    } catch (const ChannelClosed &) {
        throw std::runtime_error("corruption was reported as normal EOF");
    } catch (const std::runtime_error &error) { corrupt = std::string_view(error.what()).find("corrupt") != std::string_view::npos; }
    expect_true(corrupt);

    // Validate metadata before indexing the ring buffer.
    queue.head = Channel::capacity;
    corrupt    = false;
    try {
        (void)child.tryReceive();
    } catch (const std::runtime_error &error) { corrupt = std::string_view(error.what()).find("corrupt") != std::string_view::npos; }
    expect_true(corrupt);
    expect_eq(::munmap(memory, sizeof(Shared)), 0);
}

void processSignal() {
    using gentest::harness::detail::Fd;
    using gentest::harness::detail::submitSignal;
    const auto pid = ::fork();
    assert_true(pid >= 0, "fork signal target");
    if (pid == 0) {
        for (;;) {
            ::pause();
        }
    }
    Fd process(static_cast<int>(::syscall(SYS_pidfd_open, pid, 0)));
    if (process.value < 0) {
        ::kill(pid, SIGKILL);
        ::waitpid(pid, nullptr, 0);
        throw std::runtime_error("open signal target pidfd");
    }
    struct Reap {
        pid_t pid;
        int   pidfd;
        bool  done{};
        ~Reap() {
            if (!done) {
                ::syscall(SYS_pidfd_send_signal, pidfd, SIGKILL, nullptr, 0);
                while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
            }
        }
    } cleanup{pid, process.value};

    expect_true(submitSignal(process.value, false, 0));
    expect_true(submitSignal(process.value, false, SIGTERM));
    pollfd pending{.fd = process.value, .events = POLLIN, .revents = 0};
    assert_eq(::poll(&pending, 1, 5000), 1);
    int status{};
    expect_eq(::waitpid(pid, &status, 0), pid);
    cleanup.done = true;
    expect_true(WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM);

    // Reaping between collection and submission deterministically takes ESRCH.
    expect_false(submitSignal(process.value, false, SIGTERM));
    expect_false(submitSignal(process.value, true, SIGTERM));
    for (int value : {-1, NSIG, std::numeric_limits<int>::max()}) {
        bool invalid = false;
        try {
            (void)submitSignal(process.value, true, value);
        } catch (const std::invalid_argument &) { invalid = true; }
        expect_true(invalid);
    }
    bool badDescriptor = false;
    try {
        (void)submitSignal(-1, false, SIGTERM);
    } catch (const std::system_error &error) { badDescriptor = error.code().value() == EBADF; }
    expect_true(badDescriptor);
}

auto local(std::vector<std::string> modes) -> SessionSpec {
    SessionSpec spec;
    spec.topology.nodes.push_back({.name = "host"});
    for (auto &mode : modes) {
        spec.programs.push_back({.node = "host", .command = {HARNESS_PEER, std::move(mode)}});
    }
    return spec;
}

auto composition() -> awaitable<> {
    auto session = co_await Session::start(local({"echo", "echo"}));
    co_await when_all(session.launch(0), session.launch(1));
    auto [a, b] = co_await when_all(session.receive(0), session.receive(1));
    expect_eq(a.payload, std::string("ready"));
    expect_eq(b.payload, std::string("ready"));

    const auto runner  = std::this_thread::get_id();
    const auto timeout = co_await wait_for(session.receive(0), 10ms);
    expect_true(timeout.timed_out());
    session.send(0, {.tag = 5, .payload = "after cancellation"});
    const auto message = co_await session.receive(0);
    expect_eq(message.payload, std::string("after cancellation"));
    expect_true(std::this_thread::get_id() == runner);

    auto winner = co_await when_any(session.receive(0), yield());
    expect_eq(winner.index(), std::size_t{1});

    // More cancellations than the supervisor's bounded wait table can hold.
    // Each cancelled operation must unregister before the next one is admitted.
    for (unsigned i = 0; i != Channel::capacity * 2; ++i) {
        expect_true((co_await wait_for(session.wait(0), 2ms)).timed_out());
    }
    const auto live = co_await session.inspect(0);
    expect_true(live.running);
    expect_false(live.result.success());
    bool invalid = false;
    try {
        (void)co_await session.wait(std::numeric_limits<std::size_t>::max());
    } catch (const std::out_of_range &) { invalid = true; }
    expect_true(invalid);
    session.send(0, {.tag = 9, .payload = {}});
    session.send(1, {.tag = 9, .payload = {}});
    auto [left, right] = co_await when_all(session.wait(0), session.wait(1));
    expect_true(left.success());
    expect_true(right.success());
    co_await session.stop();
    co_await session.stop();
    bool closed = false;
    try {
        (void)co_await session.receive(0);
    } catch (const std::logic_error &) { closed = true; }
    expect_true(closed);
}

auto signals() -> awaitable<> {
    auto session    = co_await Session::start(local({"echo", "echo", "exit_messages"}));
    bool unlaunched = false;
    try {
        (void)co_await session.signal(0, SIGTERM);
    } catch (const std::runtime_error &) { unlaunched = true; }
    expect_true(unlaunched);
    bool invalidIndex = false;
    try {
        (void)co_await session.signal(std::numeric_limits<std::size_t>::max(), SIGTERM);
    } catch (const std::out_of_range &) { invalidIndex = true; }
    expect_true(invalidIndex);

    co_await when_all(session.launch(0), session.launch(1));
    (void)co_await when_all(session.receive(0), session.receive(1));
    expect_eq(co_await session.signal(0, 0), SignalResult::sent);
    expect_eq(co_await session.signal(0, SIGSTOP), SignalResult::sent);
    expect_true((co_await session.inspect(0)).running);
    expect_eq(co_await session.signal(0, SIGCONT), SignalResult::sent);
    expect_eq(co_await session.signal(0, SIGTERM), SignalResult::sent);
    expect_true(signaledBy(co_await session.wait(0), SIGTERM));
    expect_eq(co_await session.signal(0, SIGKILL), SignalResult::alreadyExited);

    // Invalid signals remain errors even after that program exits.
    for (int value : {-1, NSIG, std::numeric_limits<int>::max()}) {
        bool invalid = false;
        try {
            (void)co_await session.signal(0, value);
        } catch (const std::invalid_argument &) { invalid = true; }
        expect_true(invalid);
    }
    session.send(1, {.tag = 7, .payload = "other program survives"});
    expect_eq((co_await session.receive(1)).payload, std::string("other program survives"));

    // Exit and signal may win in either order; both results retain the index.
    session.send(1, {.tag = 9, .payload = {}});
    const auto submitted = co_await session.signal(1, SIGTERM);
    expect_true(submitted == SignalResult::sent || submitted == SignalResult::alreadyExited);
    const auto exited = co_await session.wait(1);
    expect_true(exited.success() || signaledBy(exited, SIGTERM));
    expect_eq(co_await session.signal(1, SIGTERM), SignalResult::alreadyExited);

    // Process completion does not discard final application messages.
    co_await session.launch(2);
    expect_true((co_await session.wait(2)).success());
    expect_eq((co_await session.receive(2)).payload, std::string("first"));
    expect_eq((co_await session.receive(2)).payload, std::string("last"));
    bool closed = false;
    try {
        (void)co_await session.receive(2);
    } catch (const ChannelClosed &) { closed = true; }
    expect_true(closed);
    co_await session.stop();
}

auto signalCancellation() -> awaitable<> {
    auto spec       = local({"echo"});
    spec.supervisor = HARNESS_SIGNAL_CANCELLATION_SUPERVISOR;
    auto session    = co_await Session::start(std::move(spec));
    co_await session.launch(0);

    // The helper withholds the acknowledgement until it sees cancellation.
    // Its message is published only after the real target has received TERM.
    const auto completed = co_await when_any(session.signal(0, SIGTERM), session.receive(0));
    expect_eq(completed.index(), std::size_t{1});
    expect_true(signaledBy(co_await session.wait(0), SIGTERM));
    expect_eq(co_await session.signal(0, SIGTERM), SignalResult::alreadyExited);
    co_await session.stop();
}

auto failures() -> awaitable<> {
    auto spec                = local({"echo", "crash", "output"});
    spec.programs[0].command = {"/gentest-missing-executable"};
    auto session             = co_await Session::start(std::move(spec));
    co_await session.launch(0);
    auto failed = co_await session.wait(0);
    expect_true(failed.exit == ProcessExit::launchFailed);
    expect_false(failed.ready);
    expect_true(failed.diagnostic.find("/gentest-missing-executable") != std::string::npos, failed.diagnostic);
    co_await session.launch(1);
    (void)co_await session.receive(1);
    session.send(1, {.tag = 2, .payload = "exit"});
    bool died = false;
    try {
        (void)co_await session.receive(1);
    } catch (const ChannelClosed &) { died = true; }
    expect_true(died);
    died = false;
    try {
        session.send(1, {.payload = "late"});
    } catch (const ChannelClosed &) { died = true; }
    expect_true(died);
    expect_true(exitedWith(co_await session.wait(1), 23));
    co_await session.launch(2);
    const auto output = co_await session.wait(2);
    expect_true(output.success());
    expect_true(output.standardOutput.truncated);
    expect_true(output.standardOutput.bytes.ends_with("stdout tail\n"));
    expect_true(output.standardError.truncated);
    expect_true(output.standardError.bytes.ends_with("stderr tail\n"));

    bool commandFailed = false;
    try {
        (void)co_await session.execute("host", {"ip", "address", "show", "dev", "absent"});
    } catch (const std::runtime_error &error) { commandFailed = std::string_view(error.what()).find("absent") != std::string_view::npos; }
    expect_true(commandFailed);
    expect_true((co_await session.execute("host", {"ip", "address", "show", "dev", "lo"})).find("127.0.0.1") != std::string::npos);

    // Successful command stdout is returned whole up to one reply payload, not
    // failed at the 1500-byte program-output tail.
    for (int address = 1; address <= 25; ++address) {
        (void)co_await session.execute("host", {"ip", "address", "add", "10.9.0." + std::to_string(address) + "/32", "dev", "lo"});
    }
    const auto addresses = co_await session.execute("host", {"ip", "address", "show", "dev", "lo"});
    expect_true(addresses.size() > 1500);
    expect_true(addresses.find("127.0.0.1") != std::string::npos && addresses.find("10.9.0.25/32") != std::string::npos);

    // Stdout that cannot fit in a reply fails explicitly instead of returning a tail.
    for (int address = 26; address <= 60; ++address) {
        (void)co_await session.execute("host", {"ip", "address", "add", "10.9.0." + std::to_string(address) + "/32", "dev", "lo"});
    }
    std::string oversized;
    try {
        (void)co_await session.execute("host", {"ip", "address", "show", "dev", "lo"});
    } catch (const std::runtime_error &error) { oversized = error.what(); }
    expect_true(oversized.find("output exceeds") != std::string::npos);

    // A failing command names its exit status and says when stderr was truncated.
    std::string batch;
    for (int line = 0; line != 80; ++line) {
        batch += "address show dev absent\n";
    }
    std::string truncatedFailure;
    try {
        (void)co_await session.execute("host", {"ip", "-force", "-batch", "-"}, batch);
    } catch (const std::runtime_error &error) { truncatedFailure = error.what(); }
    expect_true(truncatedFailure.starts_with("namespace command failed: ip: exit status 1 (stderr truncated"));
    expect_true(truncatedFailure.find("absent") != std::string::npos);
    co_await session.stop();

    // The supervisor's own configuration errors reach start() too.
    auto invalid = local({});
    invalid.topology.nodes.push_back({.name = "second", .bridgeAddress = "invalid"});
    bool rejected = false;
    try {
        (void)co_await Session::start(std::move(invalid));
    } catch (const std::runtime_error &) { rejected = true; }
    expect_true(rejected);
}

auto orphans() -> awaitable<> {
    // The inner shell backgrounds a short-lived process and exits, so that
    // process is reparented to the supervisor (namespace PID 1). The program
    // reports whether it was reaped or left behind as a zombie.
    SessionSpec spec;
    spec.topology.nodes.push_back({.name = "host"});
    spec.programs.push_back({.node    = "host",
                             .command = {"/bin/sh", "-c",
                                         "orphan=$(sh -c 'true & echo $!'); i=0;"
                                         "while [ -e /proc/$orphan ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done;"
                                         "if [ -e /proc/$orphan ]; then grep State /proc/$orphan/status; exit 1; fi;"
                                         "echo reaped"}});
    auto session = co_await Session::start(std::move(spec));
    co_await session.launch(0);
    const auto result = co_await session.wait(0);
    expect_true(result.success(), result.standardOutput.bytes);
    expect_true(result.standardOutput.bytes.find("reaped") != std::string::npos, result.standardOutput.bytes);
    co_await session.stop();
}

template <std::size_t... Index> auto inspectConcurrently(Session &session, std::index_sequence<Index...>) -> awaitable<std::size_t> {
    auto results = co_await when_all(((void)Index, session.inspect(0))...);
    co_return std::apply([](const auto &...result) { return (std::size_t{result.running ? 1U : 0U} + ...); }, results);
}

auto controlBackpressure() -> awaitable<> {
    auto session = co_await Session::start(local({"echo"}));
    co_await session.launch(0);
    expect_eq((co_await session.receive(0)).payload, std::string("ready"));

    // The supervisor runs a command synchronously, so requests sent meanwhile
    // queue up: far more than the 16-slot control queue holds. Once it is free,
    // it answers each inspect immediately, so the replies arrive in a burst too.
    std::string busy;
    for (int line = 0; line != 180; ++line) {
        busy += "link set dev lo up\n";
    }
    constexpr std::size_t requests = 40;
    auto [output, running]         = co_await when_all(session.execute("host", {"ip", "-batch", "-"}, busy),
                                                       inspectConcurrently(session, std::make_index_sequence<requests>{}));
    expect_true(output.empty());
    expect_eq(running, requests);

    // A full queue is backpressure, not failure: the session remains usable.
    expect_true((co_await session.inspect(0)).running);
    co_await session.stop();
}

// Mistakes in a specification are reported before anything starts: a session
// that did start would fail with another error, because its supervisor is missing.
auto invalidSpecs() -> awaitable<> {
    const auto expectInvalid = [](std::string_view reason, auto change) -> awaitable<> {
        auto spec       = local({"echo"});
        spec.supervisor = "/gentest-missing-supervisor";
        spec.topology.nodes.push_back({.name = "other"});
        change(spec);
        std::string message;
        try {
            (void)co_await Session::start(std::move(spec));
        } catch (const std::invalid_argument &error) { message = error.what(); }
        expect_true(message.find(reason) != std::string::npos, "expected \"" + std::string(reason) + "\", got \"" + message + "\"");
    };
    const LinkEnd host{.node = "host", .interface = "eth0"}, other{.node = "other", .interface = "eth0"};

    co_await expectInvalid("1 to 16 nodes", [](SessionSpec &spec) { spec.topology.nodes.clear(); });
    co_await expectInvalid("1 to 16 nodes", [](SessionSpec &spec) {
        for (int i = 0; i != 15; ++i) {
            spec.topology.nodes.push_back({.name = "node" + std::to_string(i)});
        }
    });
    co_await expectInvalid("\"Host\" is not a network name", [](SessionSpec &spec) { spec.topology.nodes.push_back({.name = "Host"}); });
    co_await expectInvalid("duplicate node \"host\"", [](SessionSpec &spec) { spec.topology.nodes.push_back({.name = "host"}); });
    co_await expectInvalid("program 1 names unknown node \"hots\"",
                           [](SessionSpec &spec) { spec.programs.push_back({.node = "hots", .command = {HARNESS_PEER}}); });
    co_await expectInvalid("link names unknown node \"hots\"", [&](SessionSpec &spec) {
        spec.topology.links = {{.left = host, .right = {.node = "hots", .interface = "eth0"}}};
    });
    co_await expectInvalid("\"\" is not a network name",
                           [&](SessionSpec &spec) { spec.topology.links = {{.left = {.node = "host"}, .right = other}}; });
    co_await expectInvalid("route names unknown node \"hots\"", [](SessionSpec &spec) { spec.topology.routes = {{.node = "hots"}}; });
    co_await expectInvalid("NAT names unknown node \"hots\"", [](SessionSpec &spec) { spec.topology.nats = {{.node = "hots"}}; });
    co_await expectInvalid("observer requires a watchdog", [](SessionSpec &spec) {
        struct Observer final : NotificationObserver {
            void onNotification(const Notification &) override {}
            void onExpired(const WatchdogFailure &) override {}
        };
        spec.programs[0].notificationObserver = std::make_shared<Observer>();
    });
    co_await expectInvalid("GENTEST_HARNESS_SUPERVISOR", [](SessionSpec &spec) { spec.supervisor.clear(); });

    // The topology and each program must fit in one channel message.
    const std::string oversized(Channel::maxPayload + 1, 'x');
    co_await expectInvalid("is not a network name", [&](SessionSpec &spec) { spec.topology.nodes.push_back({.name = oversized}); });
    co_await expectInvalid("the topology exceeds the 4096-byte channel payload",
                           [&](SessionSpec &spec) { spec.topology.nodes[0].bridgeAddress = oversized; });
    co_await expectInvalid("program 0 exceeds the 4096-byte channel payload",
                           [&](SessionSpec &spec) { spec.programs[0].command.push_back(oversized); });
    co_await expectInvalid("borrowed descriptor 1000000 is not open",
                           [](SessionSpec &spec) { spec.programs[0].inheritedFds = {{.source = 1'000'000, .target = 40}}; });
}

// A mistake in a command is reported like a mistake in the specification.
auto invalidCommands() -> awaitable<> {
    auto       session       = co_await Session::start(local({}));
    const auto expectInvalid = [&](std::string_view reason, std::string node, std::vector<std::string> command) -> awaitable<> {
        std::string message;
        try {
            (void)co_await session.execute(std::move(node), std::move(command));
        } catch (const std::invalid_argument &error) { message = error.what(); }
        expect_true(message.find(reason) != std::string::npos, "expected \"" + std::string(reason) + "\", got \"" + message + "\"");
    };
    co_await expectInvalid("unknown node \"hots\"", "hots", {"ip", "link"});
    co_await expectInvalid("the command exceeds the 4096-byte channel payload", "host", {"ip", std::string(Channel::maxPayload + 1, 'x')});
    co_await expectInvalid("execute supports ip, nft and tc only", "host", {});
    co_await expectInvalid("execute supports ip, nft and tc only", "host", {"sysctl", "-a"});
    co_await expectInvalid("NUL in command argument", "host", {"ip", std::string("li\0nk", 5)});

    // No mistake affects the session.
    expect_true((co_await session.execute("host", {"ip", "link"})).find("lo:") != std::string::npos, "the session no longer runs commands");
    co_await session.stop();
}

// The session's environment entries replace inherited ones and keep the others.
auto environment() -> awaitable<> {
    auto  spec               = local({});
    auto &program            = spec.programs.emplace_back();
    program.node             = "host";
    program.command          = {"/bin/sh", "-c", "echo \"$HOME $GENTEST_ADDED\"; [ -n \"$PATH\" ]"};
    program.extraEnvironment = {{"HOME", "/replaced"}, {"GENTEST_ADDED", "added"}};
    auto session             = co_await Session::start(std::move(spec));
    co_await session.launch(0);
    const auto result = co_await session.wait(0);
    expect_true(result.success(), "PATH was not inherited");
    expect_eq(result.standardOutput.bytes, std::string("/replaced added\n"));
    co_await session.stop();
}

// A test body and its fixture may both stop a session.
auto overlappingStops() -> awaitable<> {
    auto session = co_await Session::start(local({"echo"}));
    co_await session.launch(0);
    (void)co_await session.receive(0);
    std::string pending;
    const auto  waitForProgram = [&]() -> awaitable<> {
        try {
            (void)co_await session.wait(0);
        } catch (const std::exception &error) { pending = error.what(); }
    };
    co_await when_all(waitForProgram(), session.stop(), session.stop());
    expect_eq(pending, std::string("session closed"));
    co_await session.stop();
}

auto movedSession() -> awaitable<> {
    auto source = co_await Session::start(local({"exit_messages"}));
    co_await source.launch(0);
    std::optional<Session> moved;
    const auto             moveSession = [&]() -> awaitable<> {
        moved.emplace(std::move(source));
        co_return;
    };
    const auto [result, done] = co_await when_all(source.wait(0), moveSession());
    (void)done;
    expect_true(result.success());
    co_await moved->stop();
}

auto startup() -> awaitable<> {
    auto stalled       = local({});
    stalled.supervisor = HARNESS_STALLED;
    const auto result  = co_await wait_for(Session::start(std::move(stalled)), 20ms);
    expect_true(result.timed_out());

    auto missing       = local({});
    missing.supervisor = "/gentest-missing-supervisor";
    bool rejected      = false;
    try {
        (void)co_await Session::start(std::move(missing));
    } catch (const ChannelClosed &) {
        throw std::runtime_error("supervisor failure was reported as normal EOF");
    } catch (const std::runtime_error &) { rejected = true; }
    expect_true(rejected);

    // Other async cases own children concurrently. Check that a new session
    // works after both failure paths; namespace cleanup has separate tests.
    auto recovered = co_await Session::start(local({"echo"}));
    co_await recovered.launch(0);
    expect_eq((co_await recovered.receive(0)).payload, std::string("ready"));
    co_await recovered.stop();
}

auto descriptorLimits() -> awaitable<> {
    // The runner pidfd follows all program channel triples. Exercise both ends of
    // that layout and exchange distinct payloads through every populated slot.
    for (const std::size_t count : {0U, 16U}) {
        auto session = co_await Session::start(local(std::vector<std::string>(count, "echo")));
        for (std::size_t i = 0; i != count; ++i) {
            co_await session.launch(i);
            expect_eq((co_await session.receive(i)).payload, std::string("ready"));
            const auto payload = "participant-" + std::to_string(i);
            session.send(i, {.tag = 1, .payload = payload});
            expect_eq((co_await session.receive(i)).payload, payload);
            session.send(i, {.tag = 9, .payload = {}});
            expect_true((co_await session.wait(i)).success());
        }
        co_await session.stop();
    }
}

auto namespaceProcesses(std::uint64_t inode) -> unsigned {
    unsigned found{};
    for (const auto &entry : std::filesystem::directory_iterator("/proc")) {
        struct stat info{};
        if (::stat((entry.path() / "ns/pid").c_str(), &info) == 0 && info.st_ino == inode) {
            ++found;
        }
    }
    return found;
}

void runnerDeath() {
    int handoff[2];
    assert_true(::pipe(handoff) == 0, "handoff pipe failed");
    const auto pid = ::fork();
    assert_true(pid >= 0, "owner fork failed");
    if (pid == 0) {
        ::close(handoff[0]);
        const auto value = std::to_string(handoff[1]);
        ::setenv("GENTEST_OWNER_HANDOFF", value.c_str(), 1);
        ::execl(HARNESS_OWNER, HARNESS_OWNER, "--no-color", nullptr);
        ::_exit(127);
    }
    ::close(handoff[1]);
    pollfd               pending{.fd = handoff[0], .events = POLLIN, .revents = 0};
    const auto           ready = ::poll(&pending, 1, 10000);
    std::array<char, 64> text{};
    const auto           size = ready == 1 ? ::read(handoff[0], text.data(), text.size() - 1) : -1;
    ::close(handoff[0]);
    // Always reap the victim, including a failed handshake.
    ::kill(pid, SIGKILL);
    ::waitpid(pid, nullptr, 0);
    assert_true(size > 0, "runner did not publish a namespace");
    const auto inode = std::stoull(text.data());

    // Wait on actual processes, not a sleep/retry loop. Every descendant must
    // disappear when its session owner dies, including the TERM-ignoring child.
    std::vector<int> processes;
    for (const auto &entry : std::filesystem::directory_iterator("/proc")) {
        struct stat info{};
        if (::stat((entry.path() / "ns/pid").c_str(), &info) == 0 && info.st_ino == inode) {
            const auto child = std::stoi(entry.path().filename().string());
            const auto fd    = static_cast<int>(::syscall(SYS_pidfd_open, child, 0));
            if (fd >= 0) {
                processes.push_back(fd);
            }
        }
    }
    for (int fd : processes) {
        pollfd process{.fd = fd, .events = POLLIN, .revents = 0};
        expect_true(::poll(&process, 1, 5000) == 1);
        ::close(fd);
    }
    expect_eq(namespaceProcesses(inode), 0U);
}
auto cleanup() -> awaitable<> {
    std::uint64_t inode{};
    {
        auto session = co_await Session::start(local({"fork"}));
        co_await session.launch(0);
        inode = std::stoull((co_await session.receive(0)).payload);
        expect_true(namespaceProcesses(inode) >= 3);
    }
    expect_eq(namespaceProcesses(inode), 0U);
}

auto forwarding() -> awaitable<> {
    SessionSpec spec;
    spec.topology.nodes = {{.name = "defaults"},
                           {.name = "ipv4", .ipv4Forwarding = true},
                           {.name = "ipv6", .ipv6Forwarding = true},
                           {.name = "both", .ipv4Forwarding = true, .ipv6Forwarding = true}};
    for (const auto &node : spec.topology.nodes) {
        spec.programs.push_back({.node = node.name, .command = {"sysctl", "-n", "net.ipv4.ip_forward", "net.ipv6.conf.all.forwarding"}});
    }

    // Observe fresh kernel defaults independently of the harness configuration.
    // A false flag must preserve them even on hosts whose IPv4 default is one.
    spec.programs.push_back(
        {.node = "defaults", .command = {"unshare", "--net", "sysctl", "-n", "net.ipv4.ip_forward", "net.ipv6.conf.all.forwarding"}});
    auto                       session = co_await Session::start(std::move(spec));
    std::array<std::string, 5> observed;
    for (std::size_t i = 0; i != observed.size(); ++i) {
        co_await session.launch(i);
        const auto result = co_await session.wait(i);
        assert_true(result.success(), result.standardError.bytes);
        expect_false(result.standardOutput.truncated);
        observed[i] = result.standardOutput.bytes;
    }
    co_await session.stop();

    std::istringstream baseline(observed[4]);
    unsigned           ipv4{}, ipv6{};
    assert_true(static_cast<bool>(baseline >> ipv4 >> ipv6), "missing fresh namespace forwarding defaults");
    expect_eq(observed[0], observed[4]);
    expect_eq(observed[1], "1\n" + std::to_string(ipv6) + '\n');
    expect_eq(observed[2], std::to_string(ipv4) + "\n1\n");
    expect_eq(observed[3], std::string("1\n1\n"));
}

auto forwardingFailure() -> awaitable<> {
    auto spec           = local({});
    spec.supervisor     = HARNESS_FORWARDING_FAILURE_SUPERVISOR;
    spec.topology.nodes = {{.name = "configured", .ipv4Forwarding = true}, {.name = "failing", .ipv6Forwarding = true}};

    std::string failure;
    try {
        (void)co_await Session::start(std::move(spec));
    } catch (const std::runtime_error &error) { failure = error.what(); }
    expect_true(failure.starts_with("namespace command failed: sysctl:"));

    // The failing command publishes its live PID namespace before unwinding.
    // Its supervisor and all previously created keepers must already be gone.
    const std::string marker   = "injected IPv6 forwarding failure in PID namespace ";
    const auto        position = failure.find(marker);
    assert_true(position != std::string::npos, failure);
    const auto inode = std::stoull(failure.substr(position + marker.size()));
    assert_true(inode != 0, "missing failed session namespace");
    expect_eq(namespaceProcesses(inode), 0U);
}

auto command(Session &session, unsigned peer, unsigned tag, std::string payload = {}) -> awaitable<std::string> {
    session.send(peer, {.tag = tag, .payload = std::move(payload)});
    auto message = co_await session.receive(peer);
    expect_eq(message.tag, tag);
    co_return std::move(message.payload);
}

// Start one UDP peer on each node. Programs keep the order of the nodes.
auto startUdpPeers(Topology topology, const char *mode, std::vector<std::string> nodes) -> awaitable<Session> {
    SessionSpec spec;
    spec.topology = std::move(topology);
    for (auto &node : nodes) {
        spec.programs.push_back({.node = std::move(node), .command = {HARNESS_PEER, mode}});
    }
    const auto count   = spec.programs.size();
    auto       session = co_await Session::start(std::move(spec));
    for (std::size_t i = 0; i != count; ++i) {
        co_await session.launch(i);
        expect_eq((co_await session.receive(i)).payload, std::string("ready"));
    }
    co_return session;
}
auto stopUdpPeers(Session &session, unsigned count) -> awaitable<> {
    for (unsigned i = 0; i != count; ++i) {
        session.send(i, {.tag = 9, .payload = {}});
        expect_true((co_await session.wait(i)).success());
    }
    co_await session.stop();
}

// One datagram as its receiver saw it. Both peers read the same host clock.
struct Observation {
    std::string              source, payload;
    unsigned                 port{}, hopLimit{};
    std::chrono::nanoseconds latency{};
};
auto observe(Session &session, unsigned sender, unsigned receiver, std::string destination, std::string payload) -> awaitable<Observation> {
    // Request the receive first, so its wait normally covers the arrival.
    session.send(receiver, {.tag = 4, .payload = {}});
    session.send(sender, {.tag = 2, .payload = destination + " " + payload});
    auto [sent, received] = co_await when_all(session.receive(sender), session.receive(receiver));
    assert_eq(sent.tag, 2U);
    assert_true(received.tag == 4 && received.payload != "none", "expected datagram did not arrive: " + payload);

    Observation        result;
    std::int64_t       arrival{};
    std::istringstream input(received.payload);
    input >> arrival >> result.hopLimit >> result.source >> result.port >> result.payload;
    assert_true(!input.fail(), "invalid observation: " + received.payload);
    result.latency = std::chrono::steady_clock::duration(arrival - std::stoll(sent.payload));
    co_return result;
}

// Read "packets N" from an nftables counter.
auto packets(Session &session, std::string node, std::vector<std::string> counter) -> awaitable<std::uint64_t> {
    std::vector<std::string> arguments{"nft", "list", "counter"};
    arguments.insert(arguments.end(), counter.begin(), counter.end());
    const auto        listing = co_await session.execute(std::move(node), std::move(arguments));
    const std::string label   = "packets ";
    const auto        found   = listing.find(label);
    assert_true(found != std::string::npos, listing);
    co_return std::stoull(listing.substr(found + label.size()));
}

auto statefulNat() -> awaitable<> {
    auto session = co_await startUdpPeers(harness_examples::twoNat(), "udp", {"internet", "peer_a", "peer_b"});

    // Unsolicited inbound traffic must not create a path into either LAN.
    std::array<std::string, 2> mappings;
    for (unsigned i = 1; i != 3; ++i) {
        (void)co_await command(session, 0, 2, "198.18.0." + std::to_string(i + 1) + " 5000 unsolicited");
        expect_eq(co_await command(session, i, 3), std::string("none"));
        (void)co_await command(session, i, 2, "198.18.0.1 5000 discover");
        const auto         observed = co_await command(session, 0, 3);
        std::istringstream discovery(observed);
        std::string        address, payload;
        unsigned           port{};
        discovery >> address >> port >> payload;
        assert_true(!discovery.fail(), "invalid externally observed datagram");
        expect_eq(address, "198.18.0." + std::to_string(i + 1));
        expect_eq(payload, std::string("discover"));
        expect_true(port > 0 && port <= 65535);
        const auto mapped = address + " " + std::to_string(port);
        mappings[i - 1]   = mapped;
        (void)co_await command(session, 0, 2, mapped + " reply");
        expect_eq(co_await command(session, i, 3), std::string("198.18.0.1 5000 reply"));
    }

    // Deliberately let A's first punch arrive before B sends. Unmapped WAN
    // traffic must not reserve the reverse tuple and remap B's advertised port.
    (void)co_await command(session, 1, 2, mappings[1] + " early");
    expect_eq(co_await command(session, 2, 3), std::string("none"));
    (void)co_await command(session, 2, 2, mappings[0] + " punch_b");
    expect_eq(co_await command(session, 1, 3), mappings[1] + " punch_b");
    (void)co_await command(session, 1, 2, mappings[1] + " punch_a");
    expect_eq(co_await command(session, 2, 3), mappings[0] + " punch_a");

    // Kernel policy, independently observed packets, and IPC remain distinct.
    (void)co_await session.execute("nat_a", {"nft", "-f", "-"},
                                   "table inet block {\n counter dropped {}\n chain forward {\n type filter hook forward priority -10;\n "
                                   "meta l4proto udp counter name dropped drop\n }\n}\n");
    (void)co_await command(session, 1, 2, "198.18.0.1 5000 blocked");
    expect_eq(co_await command(session, 0, 3), std::string("none"));
    expect_eq(co_await command(session, 1, 7, "control survives"), std::string("control survives"));
    const auto counter = co_await session.execute("nat_a", {"nft", "list", "counter", "inet", "block", "dropped"});
    expect_true(counter.find("packets 1 ") != std::string::npos);
    co_await stopUdpPeers(session, 3);
}

auto netemDelay() -> awaitable<> {
    constexpr auto     delay     = 50ms;
    constexpr unsigned datagrams = 5;

    auto session = co_await startUdpPeers(harness_examples::twoNat(), "udp", {"internet", "peer_a", "peer_b"});
    (void)co_await session.execute("nat_a", {"tc", "qdisc", "add", "dev", "wan", "root", "netem", "delay", "50ms"});

    // Only gateway A is impaired. Peer B's path is the control: it shows that
    // the delay comes from that qdisc and not from a slow host.
    const std::string filler(1000, 'x');
    auto              direct = std::chrono::nanoseconds::max();
    for (unsigned i = 0; i != datagrams; ++i) {
        const auto payload = std::to_string(i) + filler;
        const auto slow    = co_await observe(session, 1, 0, "198.18.0.1 5000", payload);
        expect_eq(slow.source, std::string("198.18.0.2"));
        expect_eq(slow.payload, payload);
        expect_true(slow.latency >= delay, "netem released a datagram after " + std::to_string(slow.latency.count()) + " ns");

        const auto fast = co_await observe(session, 2, 0, "198.18.0.1 5000", payload);
        expect_eq(fast.source, std::string("198.18.0.3"));
        expect_eq(fast.payload, payload);
        direct = std::min(direct, fast.latency);
    }
    expect_true(direct < delay, "the fastest control datagram took " + std::to_string(direct.count()) + " ns");

    // Each gateway forwarded exactly its own peer's datagrams.
    expect_eq(co_await packets(session, "nat_a", {"ip", "gentest", "outbound"}), std::uint64_t{datagrams});
    expect_eq(co_await packets(session, "nat_b", {"ip", "gentest", "outbound"}), std::uint64_t{datagrams});

    // The impaired qdisc carried them. Compare bytes: ARP and IPv6 housekeeping
    // also pass through it, but stay far below the size of these payloads.
    const auto        qdisc = co_await session.execute("nat_a", {"tc", "-s", "qdisc", "show", "dev", "wan"});
    const std::string label = "Sent ";
    const auto        sent  = qdisc.find(label);
    assert_true(qdisc.starts_with("qdisc netem ") && qdisc.find("delay 50ms") != std::string::npos && sent != std::string::npos, qdisc);
    expect_true(std::stoull(qdisc.substr(sent + label.size())) >= datagrams * filler.size(), qdisc);
    co_await stopUdpPeers(session, 3);
}

// A new IPv6 address can't send until duplicate address detection finishes.
auto usableIpv6(Session &session, std::string node) -> awaitable<> {
    while (!(co_await session.execute(node, {"ip", "-6", "address", "show", "tentative"})).empty()) {
        co_await sleep_for(20ms);
    }
}

auto ipv6Forwarding() -> awaitable<> {
    Topology topology{
        .nodes  = {{.name = "client"}, {.name = "router", .ipv6Forwarding = true}, {.name = "server"}},
        .links  = {{.left  = {.node = "client", .interface = "eth0", .address = "fd00:1::2/64"},
                    .right = {.node = "router", .interface = "near", .address = "fd00:1::1/64"}},
                   {.left  = {.node = "router", .interface = "far", .address = "fd00:2::1/64"},
                    .right = {.node = "server", .interface = "eth0", .address = "fd00:2::2/64"}}},
        .routes = {{.node = "client", .destination = "fd00:2::/64", .gateway = "fd00:1::1"},
                   {.node = "server", .destination = "fd00:1::/64", .gateway = "fd00:2::1"}},
        .nats   = {},
    };
    auto session = co_await startUdpPeers(std::move(topology), "udp6", {"client", "server"});
    auto ready =
        co_await wait_for(when_all(usableIpv6(session, "client"), usableIpv6(session, "router"), usableIpv6(session, "server")), 10s);
    assert_true(ready.ready(), "IPv6 addresses stayed tentative");

    // Count at the router, independently of what the peers report.
    (void)co_await session.execute(
        "router", {"nft", "-f", "-"},
        "table inet observe {\n counter request {}\n counter reply {}\n"
        " chain forward {\n type filter hook forward priority 0;\n"
        " iifname \"near\" oifname \"far\" ip6 saddr fd00:1::2 ip6 daddr fd00:2::2 udp dport 5000 counter name request\n"
        " iifname \"far\" oifname \"near\" ip6 saddr fd00:2::2 ip6 daddr fd00:1::2 udp dport 5000 counter name reply\n"
        " }\n}\n");

    // The peers send with hop limit 64. Exactly one router must lower it.
    const auto request = co_await observe(session, 0, 1, "fd00:2::2 5000", "request");
    expect_eq(request.source, std::string("fd00:1::2"));
    expect_eq(request.port, 5000U);
    expect_eq(request.payload, std::string("request"));
    expect_eq(request.hopLimit, 63U);

    const auto reply = co_await observe(session, 1, 0, "fd00:1::2 5000", "reply");
    expect_eq(reply.source, std::string("fd00:2::2"));
    expect_eq(reply.port, 5000U);
    expect_eq(reply.payload, std::string("reply"));
    expect_eq(reply.hopLimit, 63U);
    expect_eq(co_await packets(session, "router", {"inet", "observe", "request"}), std::uint64_t{1});
    expect_eq(co_await packets(session, "router", {"inet", "observe", "reply"}), std::uint64_t{1});

    // The router is the only path: dropping there stops delivery.
    (void)co_await session.execute("router", {"nft", "add", "rule", "inet", "observe", "forward", "udp", "dport", "5000", "drop"});
    (void)co_await command(session, 0, 2, "fd00:2::2 5000 blocked");
    expect_eq(co_await command(session, 1, 3), std::string("none"));
    expect_eq(co_await packets(session, "router", {"inet", "observe", "request"}), std::uint64_t{2});
    co_await stopUdpPeers(session, 2);
}
} // namespace harness_tests
