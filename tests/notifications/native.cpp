#include "../../examples/notifications/native_child.h"
#include "gentest/framework_events.h"
#include "gentest/runner.h"

#include <array>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef GENTEST_WRAP_RECV
// Interrupt only the calling thread, leaving any concurrent transport alone.
static thread_local bool interruptRead;
extern "C" ssize_t       GENTEST_REAL_RECV(int, void *, std::size_t, int);
extern "C" ssize_t       GENTEST_WRAP_RECV(int fd, void *buffer, std::size_t size, int flags) {
    if (std::exchange(interruptRead, false)) {
        errno = EINTR;
        return -1;
    }
    return GENTEST_REAL_RECV(fd, buffer, size, flags);
}
#endif

namespace {
using namespace std::chrono_literals;
using namespace gentest;
constexpr ProducerIdentity identity{.id = 11, .generation = 12};

void require(bool condition, const char *why) {
    if (!condition)
        throw std::runtime_error(why);
}

void admitted(NotifyResult result) { require(result == NotifyResult::accepted, "notification rejected"); }

[[noreturn]] void hang() {
    // No cooperative yield or deadline check. Only external enforcement can
    // retire this child during the test.
    for (;;)
        std::this_thread::sleep_for(1h);
}

constexpr int shortCaseCount = 5000;

// Thousands of passing cases that finish in microseconds, as a generated
// parameter range does. Each one also reports without waiting.
int runShortCases(NativeNotificationEndpoint endpoint) {
    std::vector<std::string> names;
    names.reserve(shortCaseCount);
    for (int i = 0; i < shortCaseCount; ++i)
        names.push_back("native/short/" + std::to_string(i));
    std::vector<Case> cases;
    cases.reserve(names.size());
    for (const auto &name : names)
        cases.push_back({.name = name,
                         .fn =
                             [](void *) {
                                 for (const auto *step : {"loaded", "checked"})
                                     (void)currentNotifier().progress(step);
                             },
                         .file = __FILE__,
                         .line = __LINE__});

    auto                        sink = NativeNotificationSink::attach(std::move(endpoint), identity);
    std::array<const char *, 2> arguments{"native", "--output=failures-only"};
    const int                   result = run_cases(cases, arguments, {.notifier = Notifier(sink, identity, 1)});
    require(sink->status() == NotifyResult::accepted, "short cases overflowed the producer queue");
    return sink->close() ? result : 1;
}

int runChild(std::string_view mode, NativeNotificationEndpoint endpoint) {
    if (mode == "suite")
        return runShortCases(std::move(endpoint));
    if (mode == "silent")
        hang();
    if (mode == "disconnect") {
        endpoint = {};
        hang();
    }
    if (mode == "early")
        return 0;

    auto producer = mode == "identity" ? ProducerIdentity{.id = 11, .generation = 13} : identity;
    // The short queue holds the first two records and overflows right after them.
    auto     sink = NativeNotificationSink::attach(std::move(endpoint), producer, mode == "flood" ? 2 : 256);
    Notifier request(sink, producer, 42);
    admitted(request.start("request"));
    admitted(request.progress("validated"));
    if (mode == "stall" || mode == "identity")
        hang();
    if (mode == "cooperate") {
        while (!sink->stopRequested())
            std::this_thread::yield();
    }
    if (mode == "flood") {
        const std::string payload(4000, 'x');
        while (request.notify("pressure", payload) == NotifyResult::accepted) {}
        while (!sink->stopRequested())
            std::this_thread::yield();
        return 0;
    }
    if (mode == "work") {
        admitted(request.allowSilenceFor(10s, "still working"));
        hang();
    }
    if (mode == "observer") {
        for (int i = 0; i < 10; ++i)
            admitted(request.notify("status", "running"));
        hang();
    }
    if (mode == "other-subject") {
        const auto sibling = request.forSubject(55);
        admitted(sibling.start("sibling"));
        admitted(sibling.allowSilenceFor(10s, "independent allowance"));
        hang();
    }
    admitted(request.finish());
    if (mode == "cleanup")
        hang();
    require(sink->close(), "cleanup acknowledgment failed");
    require(sink->stopRequested() == (mode == "cooperate"), "ordinary close changed the stop request");
    if (mode == "after-close")
        hang();
    return 0;
}

struct Observer final : NotificationObserver {
    NativeProcessHandle            process{};
    bool                           block{};
    std::chrono::milliseconds      delay{};
    std::uint64_t                  received{};
    std::string                    label;
    std::optional<WatchdogFailure> failure;

    void onNotification(const Notification &event) override {
        require(event.producer == identity && event.sequence == ++received, "incorrect record ordering");
        if (event.kind == NotificationKind::progress)
            label = event.payload;
        std::this_thread::sleep_for(delay);
        if (!block || received != 1)
            return;
        // Hold the callback until the watched process exits. No reaping and
        // no timer can free this observer if it blocks watchdog enforcement.
#ifdef _WIN32
        require(WaitForSingleObject(process, INFINITE) == WAIT_OBJECT_0, "observer process wait failed");
#else
        siginfo_t info{};
        while (::waitid(P_PID, static_cast<id_t>(process), &info, WEXITED | WNOWAIT) != 0)
            require(errno == EINTR, "observer process wait failed");
#endif
    }

    void onExpired(const WatchdogFailure &expired) override { failure = expired; }
};

NativeWatchdogOutcome watch(std::span<char *> executable, std::string_view mode) {
    auto           channel = NativeNotificationChannel::create();
    example::Child child(executable, mode, channel.producer.get());
    // Retaining a writer for this scenario isolates premature process exit
    // from EOF, even if the child has already returned.
    if (mode != "early")
        channel.producer = {};
#ifdef GENTEST_WRAP_RECV
    if (mode == "interrupt") {
        // Queue the complete stream before the first drain. EINTR must not
        // be treated as an empty channel after observing process exit.
        siginfo_t info{};
        while (::waitid(P_PID, static_cast<id_t>(child.get()), &info, WEXITED | WNOWAIT) != 0)
            require(errno == EINTR, "waiting for completed producer failed");
        interruptRead = true;
    }
#endif
    auto observer     = std::make_shared<Observer>();
    observer->process = child.get();
    observer->block   = mode == "observer" || mode == "stall";

    NativeWatchdogOptions options;
    if (mode == "silent")
        options.startupTimeout = 500ms;
    if (mode == "observer")
        options.observerCapacity = 1;
    // The third record of this child waits for the first callback.
    if (mode == "other-subject") {
        options.observerCapacity = 1;
        observer->delay          = 100ms;
    }
    if (mode == "work")
        options.workTimeout = 500ms;
    if (mode == "cleanup" || mode == "after-close")
        options.cleanupTimeout = 500ms;
    if (mode == "cooperate" || mode == "flood")
        options.shutdownGrace = 1s;
    auto result = monitorNativeProcess(std::move(channel.monitor), child.get(), identity, {.inactivityTimeout = 500ms}, options, observer);
    const bool success = child.succeeded();
    require(result.processExited && !result.shutdownTimedOut, "watchdog did not observe child exit");
    if (mode == "complete" || mode == "interrupt") {
        require(success && !result.failure && !result.killSent && !result.stopRequested, "normal child failed");
        require(result.cleanupAcknowledged && result.transportClosed && result.subjectsFinished, "missing final shutdown evidence");
        require(observer->received == 3 && observer->label == "validated" && !observer->failure, "wrong observer history");
    } else {
        require(result.failure && observer->failure && result.failure->code == observer->failure->code, "lost terminal failure");
        if (mode == "early" || mode == "cooperate" || mode == "flood")
            require(success && !result.killSent, "natural exit must not become forced termination");
        else
            require(!success && result.killSent, "did not forcibly terminate stalled process");
    }
    return result;
}

void checkOverflow(std::span<char *> executable) {
    auto           channel = NativeNotificationChannel::create();
    example::Child child(executable, "silent", channel.producer.get());

    // Hold off all reads while filling the local transport. Once the buffer
    // fills, the one-slot queue cannot accept another distinct record.
    auto     sink = NativeNotificationSink::attach(std::move(channel.producer), identity, 1);
    Notifier producer(sink, identity, 42);
    admitted(producer.start());
    const std::string payload(4000, 'x');
    auto              status = NotifyResult::accepted;
    for (int i = 0; i < 10000 && status == NotifyResult::accepted; ++i)
        status = producer.notify("pressure", payload);
    require(status == NotifyResult::queue_overflow && sink->status() == status, "producer queue failed to report saturation");
    require(sink->stopRequested(), "overflowed producer was not asked to stop");

    auto outcome = monitorNativeProcess(std::move(channel.monitor), child.get(), identity, {.inactivityTimeout = 2s});
    require(outcome.failure && outcome.failure->code == WatchdogFailureCode::producer_overload && outcome.killSent && outcome.processExited,
            "monitor missed producer overload");
    require(!sink->close(), "close hid producer overflow");
}

// Runner records wait for a monitor that is behind. They must not wait for one
// that is stuck or gone.
void checkCapacity() {
    auto              channel = NativeNotificationChannel::create();
    auto              sink    = NativeNotificationSink::attach(std::move(channel.producer), identity, 4);
    Notifier          producer(sink, identity, 42);
    const std::string payload(4000, 'x');
    require(sink->awaitCapacity(0ms), "empty queue has no capacity");

    // Nothing reads yet. The transport fills up, then half of the queue.
    int accepted = 0;
    while (sink->awaitCapacity(100ms)) {
        admitted(producer.notify("pressure", payload));
        require(++accepted < 10000, "unread transport never filled");
    }
    require(sink->status() == NotifyResult::accepted, "waiting for capacity failed the sink");
    admitted(producer.notify("pressure", payload));

    // Losing the monitor ends the wait at once and leaves the error to submit().
    std::thread monitor([&] {
        std::this_thread::sleep_for(50ms);
        channel.monitor = {};
    });
    const bool  ended = sink->awaitCapacity(10s);
    monitor.join();
    require(ended && producer.progress() != NotifyResult::accepted, "lost monitor kept a runner record waiting");
}

// Nothing can deliver a stop once the monitor is gone. The sink has to report
// the lost peer and tell a cooperative worker to stop.
void checkLostMonitor() {
    auto     channel = NativeNotificationChannel::create();
    auto     sink    = NativeNotificationSink::attach(std::move(channel.producer), identity);
    Notifier producer(sink, identity, 42);
    admitted(producer.start());
    require(!sink->stopRequested(), "live monitor requested a stop");

    // Submissions return closed once the writer has retired its endpoint.
    channel.monitor  = {};
    const auto limit = std::chrono::steady_clock::now() + 5s;
    while (producer.progress() != NotifyResult::closed) {
        require(std::chrono::steady_clock::now() < limit, "lost monitor did not end the writer");
        std::this_thread::sleep_for(1ms);
    }
    require(sink->status() == NotifyResult::transport_error, "lost monitor reported another failure");
    require(sink->stopRequested(), "lost monitor did not request a stop");
    require(!sink->close(), "close hid a lost monitor");
}

#ifndef _WIN32
// A forked child has no writer thread. Every operation on the inherited sink
// must fail at once, including its destruction.
void checkFork() {
    auto       channel = NativeNotificationChannel::create();
    auto       sink    = NativeNotificationSink::attach(std::move(channel.producer), identity);
    const auto child   = ::fork();
    require(child >= 0, "fork failed");
    if (child == 0) {
        ::alarm(10);
        const bool rejected = Notifier(sink, identity, 42).start() == NotifyResult::transport_error &&
                              sink->status() == NotifyResult::transport_error && sink->stopRequested() && !sink->close();
        sink.reset();
        ::_exit(rejected ? 0 : 1);
    }

    int   status{};
    pid_t reaped{};
    do {
        reaped = ::waitpid(child, &status, 0);
    } while (reaped < 0 && errno == EINTR);
    require(reaped == child && WIFEXITED(status) && WEXITSTATUS(status) == 0, "forked child used or could not destroy the inherited sink");

    Notifier producer(sink, identity, 42);
    admitted(producer.start());
    admitted(producer.finish());
    require(sink->close(), "fork broke the parent's sink");
}
#endif

// Falls behind every few records, like a callback that writes a log.
struct SlowObserver final : NotificationObserver {
    std::uint64_t received{};

    void onNotification(const Notification &event) override {
        require(event.sequence == ++received, "incorrect record ordering");
        if (received % 64 == 0)
            std::this_thread::sleep_for(1ms);
    }
    void onExpired(const WatchdogFailure &) override {}
};

void checkShortCases(std::span<char *> executable, const std::shared_ptr<SlowObserver> &observer) {
    auto           channel = NativeNotificationChannel::create();
    example::Child child(executable, "suite", channel.producer.get());
    channel.producer   = {};
    const auto outcome = monitorNativeProcess(std::move(channel.monitor), child.get(), identity, {.inactivityTimeout = 10s}, {}, observer);
    if (outcome.failure)
        throw std::runtime_error("short cases failed the watchdog: " + outcome.failure->detail);
    require(child.succeeded(), "watched short cases failed a passing run");
    // Each case has a start, two reports and a finish.
    require(!observer || observer->received >= std::uint64_t{4} * shortCaseCount, "the observer missed records of short cases");
}

void checkIdentity() {
    auto channel = NativeNotificationChannel::create();
#ifdef _WIN32
    const auto self = GetCurrentProcess();
#else
    const auto self = ::getpid();
#endif
    try {
        (void)monitorNativeProcess(std::move(channel.monitor), self, identity, {.inactivityTimeout = 1s});
    } catch (const std::invalid_argument &) { return; }
    throw std::runtime_error("accepted a non-child process identity");
}

const WatchdogFailure &verdict(const NativeWatchdogOutcome &outcome) {
    if (!outcome.failure)
        throw std::runtime_error("expected a failure");
    return *outcome.failure;
}

void checkWatchdog(std::span<char *> executable) {
    checkIdentity();
#ifdef GENTEST_WRAP_RECV
    (void)watch(executable, "interrupt");
    require(!interruptRead, "interrupted drain path was not exercised");
#endif
    checkCapacity();
    checkLostMonitor();
#ifndef _WIN32
    checkFork();
#endif
    checkOverflow(executable);
    checkShortCases(executable, nullptr);
    checkShortCases(executable, std::make_shared<SlowObserver>());
    (void)watch(executable, "complete");

    const auto silent = watch(executable, "silent");
    require(verdict(silent).code == WatchdogFailureCode::inactivity && verdict(silent).detail.find("startup") != std::string::npos,
            "missing startup verdict");
    for (const auto *mode : {"stall", "other-subject", "cooperate"}) {
        const auto idle = watch(executable, mode);
        require(verdict(idle).code == WatchdogFailureCode::inactivity && verdict(idle).subject == 42 && verdict(idle).sequence == 2 &&
                    verdict(idle).label == "validated",
                "missing subject diagnostics");
        require(idle.stopRequested, "stop request not delivered");
        require((verdict(idle).detail.find("observer had fallen behind") != std::string::npos) ==
                    (std::string_view(mode) == "other-subject"),
                "wrong hint about the observer");
        if (std::string_view(mode) == "cooperate")
            require(!idle.subjectsFinished && idle.cleanupAcknowledged && idle.transportClosed,
                    "clean stop lost the pre-failure subject state");
    }
    const auto flood = watch(executable, "flood");
    require(verdict(flood).code == WatchdogFailureCode::producer_overload, "lost cooperative stop after overflow");
    const auto work = watch(executable, "work");
    require(verdict(work).code == WatchdogFailureCode::inactivity && verdict(work).detail.find("work") != std::string::npos,
            "silence allowance extended work deadline");
    const auto cleanup = watch(executable, "cleanup");
    require(verdict(cleanup).code == WatchdogFailureCode::shutdown_timeout && cleanup.subjectsFinished && !cleanup.cleanupAcknowledged,
            "finish incorrectly acknowledged cleanup");
    const auto closed = watch(executable, "after-close");
    require(verdict(closed).code == WatchdogFailureCode::shutdown_timeout && closed.cleanupAcknowledged && closed.transportClosed,
            "channel close incorrectly marked child exit");
    const auto early = watch(executable, "early");
    require(verdict(early).code == WatchdogFailureCode::process_exited && !early.transportClosed, "lost early exit");
    const auto lost = watch(executable, "disconnect");
    require(verdict(lost).code == WatchdogFailureCode::transport_error && lost.transportClosed, "lost transport error");
    require(verdict(watch(executable, "observer")).code == WatchdogFailureCode::observation_failure, "lost observer overflow");
    require(verdict(watch(executable, "identity")).code == WatchdogFailureCode::invalid_record, "wrong producer accepted");
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc > 2 && std::string_view(argv[1]) == "--launch")
            checkWatchdog(std::span(argv + 2, static_cast<std::size_t>(argc - 2)));
        else if (argc == 3)
            return runChild(argv[1], example::inheritedEndpoint(argv[2]));
        else
            checkWatchdog(std::span(argv, 1));
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
