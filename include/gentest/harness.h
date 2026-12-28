#pragma once

#include "gentest/async.h"
#include "gentest/harness_client.h"
#include "gentest/notification.h"
#include "gentest/process.h"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace gentest::harness {

namespace detail {
struct SessionAccess;
}

// Names of nodes and interfaces have 1 to 15 lowercase letters, digits or
// underscores.
struct Node {
    std::string name{};

    // Turn on kernel routing for one address family. False keeps the kernel's
    // default for a new network namespace.
    bool ipv4Forwarding{};
    bool ipv6Forwarding{};

    // An address such as "198.18.0.1/24" gives the node a bridge. A link end
    // without an address joins it.
    std::string bridgeAddress{};
};

struct LinkEnd {
    std::string node{};
    std::string interface{};
    // With its prefix length, such as "10.0.0.1/30".
    std::string address{};
};

struct Link {
    LinkEnd left{};
    LinkEnd right{};
};

struct Route {
    std::string node{};
    // A prefix or "default".
    std::string destination{};
    std::string gateway{};
};

// Masquerade IPv4 from the inside interface to the outside one, and accept only
// established and related traffic back.
struct Nat {
    std::string node{};
    std::string insideInterface{};
    std::string outsideInterface{};
};

struct Topology {
    std::vector<Node>  nodes{};
    std::vector<Link>  links{};
    std::vector<Route> routes{};
    std::vector<Nat>   nats{};
};

// Give a program a copy of one of the test's descriptors.
struct InheritedFd {
    int source{-1};
    // From 6 + 3 * programs.size() to 255. Lower numbers belong to the session.
    int target{-1};
};

// Soft and hard limits for one program. An unset limit is inherited.
struct ResourceLimits {
    std::optional<std::uint64_t> coreBytes{};
    std::optional<std::uint64_t> openFiles{};
    std::optional<std::uint64_t> fileBytes{};
    std::optional<std::uint64_t> cpuSeconds{};
};

struct Program {
    // The name of the node that runs it.
    std::string              node{};
    std::vector<std::string> command{};

    // Added to the inherited environment, replacing variables with the same
    // name. ProcessOptions::environment replaces the whole environment instead.
    std::map<std::string, std::string> extraEnvironment{};
    std::filesystem::path              workingDirectory{};

    // The session copies these descriptors when it starts. Keep them open until
    // Session::start() returns or runSession() calls its body. Output goes to a
    // regular file, and its ProcessOutput then stays empty.
    std::vector<InheritedFd> inheritedFds{};
    std::optional<int>       standardOutputFd{};
    std::optional<int>       standardErrorFd{};
    ResourceLimits           limits{};

    // Fail the session when the program stops reporting progress through
    // notifierFromEnvironment(). An observer requires a watchdog.
    std::optional<WatchdogConfig>         watchdog{};
    std::shared_ptr<NotificationObserver> notificationObserver{};
};

struct SessionSpec {
    Topology             topology{};
    std::vector<Program> programs{};

    // The gentest_harness_supervisor executable. Linking gentest::harness with
    // CMake sets the default; other builds define the macro or set the path.
#ifdef GENTEST_HARNESS_SUPERVISOR
    std::filesystem::path supervisor{GENTEST_HARNESS_SUPERVISOR};
#else
    std::filesystem::path supervisor{};
#endif
};

struct ProgramStatus {
    bool running{};
    // While the program runs, only the output captured so far is meaningful and
    // success() is false.
    ProcessResult result{};
};

enum class SignalResult { sent, alreadyExited };

// Runs programs on a private network. Use it from the test's own coroutine, and
// keep it alive and in place until its operations finish. Prefer runSession(),
// which always stops it and reports the failure.
//
// A program is its index in SessionSpec::programs. An index that is out of range
// throws std::out_of_range. After stop(), a failed launch or an expired watchdog,
// every operation except stop() throws.
class Session {
  public:
    // A session that isn't started. Its operations throw std::logic_error, and
    // stop() does nothing.
    Session();

    // Stops the session, but can't report a cleanup or watchdog failure.
    ~Session();
    Session(Session &&) noexcept;
    auto operator=(Session &&) noexcept -> Session &;
    Session(const Session &)                     = delete;
    auto operator=(const Session &) -> Session & = delete;

    // Build the network. Throws std::invalid_argument for a mistake in names,
    // descriptors, limits or sizes, before it starts anything, and
    // std::runtime_error if the network can't be built, for example because of a
    // malformed address.
    static auto start(SessionSpec spec) -> awaitable<Session>;

    // Start a program, once. This doesn't wait until it is ready: have it send a
    // message. If the executable can't run, wait() reports launchFailed. Any
    // other failure, or cancellation, stops the session.
    auto launch(std::size_t program) -> awaitable<>;

    // As in Channel. One receive() per program can be pending.
    void send(std::size_t program, const Message &message);
    auto receive(std::size_t program) -> awaitable<Message>;

    // Wait until the program exits. The result keeps the end of each stream, not
    // the beginning as Process does. Ready is true for every program that ran.
    auto wait(std::size_t program) -> awaitable<ProcessResult>;
    auto inspect(std::size_t program) -> awaitable<ProgramStatus>;

    // Signal the program itself, not its descendants. Sent doesn't mean that it
    // has exited. Signal zero only checks that it exists.
    auto signal(std::size_t program, int number) -> awaitable<SignalResult>;

    // Run ip, nft or tc on a node, with input as its standard input, and return
    // its standard output. The command and its input must fit in one 4096-byte
    // message. Throws std::invalid_argument if they don't, or for an unknown node
    // or another program, and std::runtime_error if the command fails.
    auto execute(std::string node, std::vector<std::string> command, std::string input = {}) -> awaitable<std::string>;

    // Stop every program and remove the network, even in a cancelled test.
    // Throws std::runtime_error for a watchdog failure or a missed deadline, but
    // only after everything is gone. stop() allows five seconds.
    auto stop() -> awaitable<>;
    auto stopUntil(Deadline cleanupDeadline) -> awaitable<>;

  private:
    friend struct detail::SessionAccess;
    struct Impl;
    struct Read;
    std::shared_ptr<Impl> impl_;
    void                  checkActive() const;
    auto                  request(std::string command, std::optional<std::stop_token> stop = {}, std::optional<Deadline> deadline = {})
        -> awaitable<Message>;
};

namespace detail {
struct SessionAccess {
    // Start with a deadline that also limits every later cleanup.
    static auto start(SessionSpec spec, Deadline cleanupDeadline) -> awaitable<Session>;
};
} // namespace detail

struct RunOptions {
    // Cancel startup and the body at this time.
    Deadline workDeadline{};
    // Finish cleanup by this time. It must be finite and after workDeadline.
    Deadline cleanupDeadline{};
};

// Everything that went wrong in runSession(). An error is null if that step
// didn't fail; rethrow it to get the original exception.
class SessionRunError : public std::runtime_error {
  public:
    SessionRunError(bool timedOut, std::exception_ptr workError, std::exception_ptr cleanupError);

    [[nodiscard]] auto timedOut() const noexcept -> bool { return timedOut_; }
    [[nodiscard]] auto workError() const noexcept -> std::exception_ptr { return workError_; }
    [[nodiscard]] auto cleanupError() const noexcept -> std::exception_ptr { return cleanupError_; }

  private:
    bool               timedOut_;
    std::exception_ptr workError_;
    std::exception_ptr cleanupError_;
};

namespace detail {
struct SessionRunOutcome {
    bool               timedOut{};
    std::exception_ptr workError{};
    std::exception_ptr cleanupError{};

    void captureStartup(const SessionRunError &failure) noexcept {
        // Only startup belongs to this session. A SessionRunError from the
        // body can describe a nested session and must remain an intact cause.
        timedOut     = timedOut || failure.timedOut();
        workError    = failure.workError();
        cleanupError = failure.cleanupError();
    }

    // Throw what runSession() documents, or return after a complete success.
    void report() const;
};

template <class Body>
auto runSessionWork(Session &session, SessionSpec &spec, RunOptions options, Body &body, SessionRunOutcome &outcome) -> awaitable<> {
    try {
        // Observe inherited cancellation before acquiring native resources.
        co_await async::yield();
        try {
            session = co_await SessionAccess::start(std::move(spec), options.cleanupDeadline);
        } catch (const SessionRunError &failure) {
            outcome.captureStartup(failure);
            co_return;
        }
        co_await std::invoke(body, session);
    } catch (...) { outcome.workError = std::current_exception(); }
}
} // namespace detail

// Start a session, run the body and always stop the session. The body takes
// Session & and returns awaitable<>. It is copied or moved into the operation,
// but whatever it captures by reference must outlive it.
//
// Throws std::invalid_argument for invalid deadlines, and SessionRunError if
// startup, the body or cleanup fails or a deadline passes. A skip, a failed
// assertion or a blocked wait in the body ends the test as it does without a
// session, unless a deadline passes or cleanup fails too. A program that fails
// isn't an error: check its ProcessResult in the body. Await this directly rather
// than in wait_until(), which can hide a cleanup failure.
template <class Body>
    requires std::same_as<std::invoke_result_t<Body &, Session &>, awaitable<>>
auto runSession(SessionSpec spec, RunOptions options, Body body) -> awaitable<> {
    if (options.cleanupDeadline <= options.workDeadline || options.cleanupDeadline == Deadline::max()) {
        throw std::invalid_argument("session cleanup requires a finite deadline after the work deadline");
    }

    Session                   session;
    detail::SessionRunOutcome outcome;
    try {
        auto result      = co_await async::wait_until(detail::runSessionWork(session, spec, options, body, outcome), options.workDeadline);
        outcome.timedOut = outcome.timedOut || !result.ready();
    } catch (...) { outcome.workError = std::current_exception(); }

    // Cleanup owns its cancellation/deadline policy. Keeping it outside the
    // timed wrapper prevents a timeout result from masking teardown failures.
    try {
        co_await session.stopUntil(options.cleanupDeadline);
    } catch (...) { outcome.cleanupError = std::current_exception(); }

    outcome.report();
}

} // namespace gentest::harness
