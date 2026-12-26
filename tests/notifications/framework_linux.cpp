// Framework source events through the bounded Linux transport: a case that
// keeps suspending must neither overflow the producer queue nor lose its
// watchdog renewal, and a case that stops must still expire.
#include "gentest/async.h"
#include "gentest/detail/generated_runtime.h"
#include "gentest/framework_events.h"
#include "gentest/runner.h"

#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <gentest/notification_linux.h>
#include <memory>
#include <optional>
#include <poll.h>
#include <span>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <vector>

namespace {
using namespace std::chrono_literals;
constexpr gentest::ProducerIdentity identity{.id = 73, .generation = 1};

void check(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

std::size_t                         yieldCount = 0;
std::chrono::steady_clock::duration yieldFor{};
std::chrono::milliseconds           stallFor{};

auto countedYields() -> gentest::awaitable<> {
    for (std::size_t i = 0; i != yieldCount; ++i) {
        co_await gentest::async::yield();
    }
}

// The documented polling pattern: keep yielding while waiting for a condition.
auto timedYields() -> gentest::awaitable<> {
    const auto until = std::chrono::steady_clock::now() + yieldFor;
    while (std::chrono::steady_clock::now() < until) {
        co_await gentest::async::yield();
    }
    // A blocked case reaches no suspension boundary and reports nothing.
    std::this_thread::sleep_for(stallFor);
}

auto countedAdapter(void *) -> gentest::detail::AsyncTaskPtr { return gentest::detail::make_async_task(countedYields()); }
auto timedAdapter(void *) -> gentest::detail::AsyncTaskPtr { return gentest::detail::make_async_task(timedYields()); }

auto makeCase(std::string_view name, gentest::detail::AsyncTaskPtr (*body)(void *)) -> gentest::Case {
    gentest::Case test{.name             = name,
                       .fn               = nullptr,
                       .file             = __FILE__,
                       .line             = __LINE__,
                       .should_skip      = false,
                       .fixture_lifetime = gentest::FixtureLifetime::None,
                       .suite            = "notifications"};
    test.async_fn = body;
    test.is_async = true;
    return test;
}

auto runCase(const gentest::Case &test, const gentest::RunConfiguration &configuration) -> int {
    const char *arguments[] = {"framework-linux", "--no-color"};
    return gentest::run_cases(std::span<const gentest::Case>(&test, 1), arguments, configuration);
}

struct Received {
    std::size_t started  = 0;
    std::size_t progress = 0;
    std::size_t finished = 0;
    bool        valid    = true;
};

// Reads until the producer shuts its end down. A slow reader is away for a
// millisecond after every batch, like a monitor on a busy machine.
auto drain(int socket, bool slow = false) -> Received {
    Received      received;
    std::uint64_t previous = 0;
    for (;;) {
        gentest::EncodedNotification record;
        const auto                   size = ::recv(socket, record.bytes.data(), record.bytes.size(), 0);
        if (size < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            pollfd wait{.fd = socket, .events = POLLIN, .revents = 0};
            static_cast<void>(::poll(&wait, 1, -1));
            continue;
        }
        if (size <= 0) {
            received.valid = received.valid && size == 0;
            return received;
        }
        record.size = static_cast<std::size_t>(size);
        gentest::Notification notification;
        if (gentest::decodeNotification(record.view(), notification) != gentest::NotifyResult::accepted ||
            notification.sequence != ++previous) {
            received.valid = false;
            return received;
        }
        received.started += notification.kind == gentest::NotificationKind::subject_started ? 1 : 0;
        received.progress += notification.kind == gentest::NotificationKind::progress ? 1 : 0;
        received.finished += notification.kind == gentest::NotificationKind::subject_finished ? 1 : 0;
        if (slow && previous % 64 == 0) {
            std::this_thread::sleep_for(1ms);
        }
    }
}

void yieldLoopCannotOverflow(std::optional<std::chrono::nanoseconds> interval) {
    constexpr std::size_t queueCapacity = 256;
    auto                  channel       = gentest::LinuxNotificationChannel::create();
    const int             producer      = channel.producer().socket;

    // Nothing reads the socket during the case. Limit its send buffer so the
    // writer reaches backpressure with a small number of suspensions.
    int       sendBuffer = 1024;
    socklen_t bufferSize = sizeof(sendBuffer);
    check(::setsockopt(producer, SOL_SOCKET, SO_SNDBUF, &sendBuffer, bufferSize) == 0, "cannot limit notification socket send buffer");
    check(::getsockopt(producer, SOL_SOCKET, SO_SNDBUF, &sendBuffer, &bufferSize) == 0 && sendBuffer > 0,
          "cannot read notification socket send buffer");

    // Each pending packet uses at least one byte. Exceed the socket and queue
    // capacities plus the one record that the writer can hold in flight.
    const auto                yields = static_cast<std::size_t>(sendBuffer) + queueCapacity + 2;
    auto                      sink   = gentest::LinuxNotificationSink::attach(channel.releaseProducer(), identity, queueCapacity);
    gentest::RunConfiguration configuration{.notifier = gentest::Notifier(sink, identity, 0)};
    if (interval) {
        configuration.suspendProgressInterval = *interval;
    }
    yieldCount      = yields;
    const auto test = makeCase("notifications/yield_loop", &countedAdapter);
    const int  rc   = runCase(test, configuration);
    check(sink->status() == gentest::NotifyResult::accepted, "yield loop faulted the bounded producer queue");
    check(rc == 0, "yield loop failed a passing run");

    Received    received;
    const int   socket = channel.monitor().socket;
    std::thread reader([&] { received = drain(socket); });
    const bool  closed = sink->close(10s);
    reader.join();
    check(closed, "producer did not drain after the yield loop");
    check(received.valid && received.started == 1 && received.finished == 1, "lifecycle records were lost or reordered");
    check(received.progress >= 1, "a progressing case delivered no progress");
    check(received.progress < yields, "progress was not coalesced");
}

auto reportingBody() -> void {
    for (int i = 0; i != 3; ++i) {
        static_cast<void>(gentest::currentNotifier().progress("step " + std::to_string(i)));
    }
}

auto reportingYield() -> gentest::awaitable<> {
    co_await gentest::async::yield();
    reportingBody();
}

// Thousands of passing cases that finish in microseconds, as a generated
// parameter range does. Names must outlive the cases that view them.
class ShortSuite {
  public:
    static constexpr std::size_t count = 5000;

    explicit ShortSuite(bool async) {
        for (std::size_t i = 0; i != count; ++i) {
            names_.push_back("notifications/short/" + std::to_string(i));
        }
        for (const auto &name : names_) {
            cases_.push_back(makeCase(
                name, +[](void *) -> gentest::detail::AsyncTaskPtr { return gentest::detail::make_async_task(reportingYield()); }));
            if (!async) {
                cases_.back().is_async = false;
                cases_.back().async_fn = nullptr;
                cases_.back().fn       = +[](void *) { reportingBody(); };
            }
        }
    }

    auto run(const gentest::RunConfiguration &configuration) const -> int {
        const char *arguments[] = {"framework-linux", "--no-color", "--output=failures-only"};
        return gentest::run_cases(cases_, arguments, configuration);
    }

  private:
    std::vector<std::string>   names_;
    std::vector<gentest::Case> cases_;
};

// The runner's own records must wait for a reader that is slower than the
// suite, and leave room for the reports each case makes without waiting.
void shortCasesCannotOutrunReader(bool async) {
    auto        channel = gentest::LinuxNotificationChannel::create();
    const int   socket  = channel.monitor().socket;
    auto        sink    = gentest::LinuxNotificationSink::attach(channel.releaseProducer(), identity);
    Received    received;
    std::thread reader([&] { received = drain(socket, true); });

    const ShortSuite suite(async);
    const int        rc     = suite.run({.notifier = gentest::Notifier(sink, identity, 0)});
    const auto       status = sink->status();
    const bool       closed = sink->close(30s);
    reader.join();
    check(status == gentest::NotifyResult::accepted, "short cases overflowed the producer queue");
    check(rc == 0 && closed, "short cases failed a passing run");
    check(received.valid && received.started == ShortSuite::count && received.finished == ShortSuite::count,
          "short cases lost lifecycle records");
    check(received.progress >= 3 * ShortSuite::count, "short cases lost application progress");
}

// The same suite against the real monitor with default options everywhere.
void shortCasesSatisfyWatchdog() {
    auto                     channel = gentest::LinuxNotificationChannel::create();
    gentest::WatchdogMonitor monitor(channel.releaseMonitor(), identity, {.inactivityTimeout = 10s});
    monitor.start();
    auto             sink = gentest::LinuxNotificationSink::attach(channel.releaseProducer(), identity);
    const ShortSuite suite(false);
    const int        rc = suite.run({.notifier = gentest::Notifier(sink, identity, 0)});
    // Drain the local queue before the monitor can finish on an empty socket.
    const bool closed = sink->close();
    monitor.finish();
    monitor.close();
    if (const auto failure = monitor.outcome().failure) {
        throw std::runtime_error("short cases failed the watchdog: " + failure->detail);
    }
    check(rc == 0 && closed, "watched short cases failed a passing run");
}

// The watchdog verdicts must survive coalescing: continuous suspension keeps
// renewing well past the timeout, and stopping afterwards still expires.
void watchdogSemantics(bool stall) {
    constexpr auto           timeout = 500ms;
    auto                     channel = gentest::LinuxNotificationChannel::create();
    gentest::WatchdogMonitor monitor(channel.releaseMonitor(), identity,
                                     {.inactivityTimeout = timeout, .maximumSilence = 1s, .maximumSubjects = 16});
    monitor.start();
    auto sink = gentest::LinuxNotificationSink::attach(channel.releaseProducer(), identity);

    yieldFor        = 3 * timeout;
    stallFor        = stall ? 3 * timeout : 0ms;
    const auto test = makeCase("notifications/watchdog", &timedAdapter);
    const int  rc   = runCase(test, {.notifier = gentest::Notifier(sink, identity, 0)});
    if (stall) {
        check(rc != 0 && sink->status() == gentest::NotifyResult::transport_error, "the run did not notice that its watchdog had failed");
    } else {
        check(rc == 0 && sink->status() == gentest::NotifyResult::accepted, "watched case failed the notification infrastructure");
        monitor.finish();
    }
    static_cast<void>(sink->close(3s));
    check(monitor.waitFor(5s), "watchdog did not complete");
    monitor.close();
    const auto outcome = monitor.outcome();
    if (stall) {
        if (!outcome.failure) {
            throw std::runtime_error("stalled case did not expire");
        }
        check(outcome.failure->code == gentest::WatchdogFailureCode::inactivity, "stalled case failed for another reason");
        check(outcome.failure->subject != 0 && outcome.failure->label == "suspend", "expiry lost the stalled subject or its last label");
    } else if (outcome.failure) {
        throw std::runtime_error("progressing case expired: code=" + std::to_string(static_cast<int>(outcome.failure->code)) +
                                 " detail=" + outcome.failure->detail);
    }
}
} // namespace

int main() {
    try {
        // Every suspension reaches the transport; the queue alone must hold.
        yieldLoopCannotOverflow(0ns);
        yieldLoopCannotOverflow(std::nullopt);
        shortCasesCannotOutrunReader(false);
        shortCasesCannotOutrunReader(true);
        shortCasesSatisfyWatchdog();
        watchdogSemantics(false);
        watchdogSemantics(true);
    } catch (const std::exception &error) {
        if (std::fprintf(stderr, "framework Linux notification regression: %s\n", error.what()) < 0) {
            return 1;
        }
        return 1;
    }
    return 0;
}
