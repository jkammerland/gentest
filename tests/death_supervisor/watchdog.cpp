// The channel between a supervised death test and its watchdog, without a
// supervisor: this process publishes and decides when the records are read.
#include "death_watchdog.h"
#include "notification_forward.h"

#include <atomic>
#include <chrono>
#include <exception>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace {
using namespace std::chrono_literals;
using gentest::NotifyResult;
using gentest::detail::DeathWatchdog;

constexpr auto interval = 500ms;

void require(bool condition, const char *why) {
    if (!condition)
        throw std::runtime_error(why);
}

void admitted(NotifyResult result) { require(result == NotifyResult::accepted, "notification rejected"); }

auto failure(DeathWatchdog &watchdog) -> std::string {
    try {
        watchdog.check();
    } catch (const std::runtime_error &error) { return error.what(); }
    return {};
}

// Many more records than the channel holds, all between two checks.
void report(const gentest::Notifier &subject, std::string_view label) {
    for (int i = 0; i < 1000; ++i)
        admitted(subject.progress(std::string(label) + " " + std::to_string(i)));
}

struct Channel {
    explicit Channel(const std::filesystem::path &path)
        : watchdog(path, interval), events(gentest::detail::deathWatchdogNotifier(path, {})) {
        admitted(events.start("case"));
    }
    DeathWatchdog     watchdog;
    gentest::Notifier events;
};

void checkBurst(const std::filesystem::path &path) {
    Channel    channel(path);
    const auto sibling = channel.events.forSubject(2);
    admitted(sibling.start("sibling"));
    for (int i = 0; i < 1000; ++i) {
        admitted(channel.events.progress("record " + std::to_string(i)));
        admitted(sibling.progress("sibling " + std::to_string(i)));
    }
    admitted(sibling.finish());
    report(channel.events, "record");
    for (int i = 0; i < 1000; ++i)
        admitted(channel.events.progress());
    require(failure(channel.watchdog).empty(), "a burst of progress failed the watchdog");

    // The burst must keep its last label, because that locates the stall.
    std::this_thread::sleep_for(interval + 100ms);
    require(failure(channel.watchdog).find("record 999") != std::string::npos, "a burst lost its last label");
}

void checkAllowanceOrder(const std::filesystem::path &path) {
    Channel channel(path);
    report(channel.events, "before");
    admitted(channel.events.allowSilenceFor(1min, "quiet"));
    require(failure(channel.watchdog).empty(), "an allowance after a burst failed the watchdog");
    std::this_thread::sleep_for(interval + 100ms);
    require(failure(channel.watchdog).empty(), "progress from before an allowance canceled it");

    // Progress after an allowance restores the normal timeout, even when both
    // still wait to be read.
    report(channel.events, "between");
    admitted(channel.events.allowSilenceFor(1min, "quiet"));
    report(channel.events, "after");
    require(failure(channel.watchdog).empty(), "progress after an allowance failed the watchdog");
    std::this_thread::sleep_for(interval + 100ms);
    require(failure(channel.watchdog).find("after 999") != std::string::npos, "an allowance outlived later progress");
}

// Only progress can be superseded. Losing any other record is still an error.
void checkOverflow(const std::filesystem::path &path) {
    Channel channel(path);
    auto    result = NotifyResult::accepted;
    for (int i = 0; i < 1000 && result == NotifyResult::accepted; ++i)
        result = channel.events.allowSilenceFor(1s);
    require(result == NotifyResult::queue_overflow, "a full channel accepted an allowance");
    require(failure(channel.watchdog).find("queue overflow") != std::string::npos, "overflow was not reported as the cause");
}

// The supervisor can empty a full channel while the producer looks for a record
// to replace. The channel then has room, although there is nothing to replace.
void checkDrainDuringReplacement(const std::filesystem::path &path) {
    static DeathWatchdog *supervisor;
    static int            drains;
    Channel               channel(path);
    for (int i = 0; i < 254; ++i)
        admitted(channel.events.allowSilenceFor(1min));
    admitted(channel.events.progress("last free slot"));

    supervisor                                = &channel.watchdog;
    drains                                    = 0;
    gentest::detail::deathWatchdogReplaceHook = [] {
        supervisor->check();
        ++drains;
    };
    const auto result                         = channel.events.progress("after the drain");
    gentest::detail::deathWatchdogReplaceHook = nullptr;
    require(drains == 1, "the full channel did not look for a record to replace");
    require(result == NotifyResult::accepted && failure(channel.watchdog).empty(), "a channel that was just drained reported an overflow");
}

void checkCapacity(const std::filesystem::path &path) {
    Channel    channel(path);
    const auto available = [&](std::chrono::milliseconds limit) {
        return gentest::detail::NotificationForwarder::awaitCapacity(channel.events, limit);
    };
    report(channel.events, "record");
    require(available(0ms), "progress alone used up the capacity");
    while (available(0ms))
        admitted(channel.events.allowSilenceFor(1min));
    require(!available(20ms), "a stuck supervisor did not end the wait");

    std::thread supervisor([&] {
        std::this_thread::sleep_for(20ms);
        channel.watchdog.check();
    });
    const bool  resumed = available(10s);
    supervisor.join();
    require(resumed, "a drained channel kept the runner waiting");
}

// The supervisor can be paused after the last check in time and see the exit
// long after the deadline. That is not the child's inactivity.
void checkLateExit(const std::filesystem::path &path) {
    Channel channel(path);
    require(failure(channel.watchdog).empty(), "a started case failed the watchdog");
    admitted(channel.events.progress("dying"));
    std::this_thread::sleep_for(interval + 100ms);
    channel.watchdog.finish();

    // The final records are still validated.
    admitted(channel.events.start("started twice"));
    bool rejected = false;
    try {
        channel.watchdog.finish();
    } catch (const std::runtime_error &) { rejected = true; }
    require(rejected, "the final drain accepted an invalid record");
}

// Publish while the supervisor reads, so both sides contend for one record.
void checkContention(const std::filesystem::path &path) {
    Channel           channel(path);
    std::atomic<bool> finished{false};
    std::thread       worker([&] {
        for (int i = 0; i < 20; ++i)
            report(channel.events, std::string(static_cast<std::size_t>(i * 50), 'x'));
        admitted(channel.events.finish());
        finished = true;
    });
    // Stop with the worker. An idle channel expires, and rightly so.
    std::string reason;
    while (!finished && reason.empty()) {
        reason = failure(channel.watchdog);
        std::this_thread::yield();
    }
    worker.join();
    require(reason.empty(), "concurrent progress failed the watchdog");
    channel.watchdog.finish();
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    try {
        const std::filesystem::path root(argv[1]);
        std::filesystem::create_directories(root);
        checkBurst(root / "burst");
        checkAllowanceOrder(root / "allowance");
        checkOverflow(root / "overflow");
        checkDrainDuringReplacement(root / "drain");
        checkCapacity(root / "capacity");
        checkLateExit(root / "late-exit");
        checkContention(root / "contention");
        std::filesystem::remove_all(root);
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
