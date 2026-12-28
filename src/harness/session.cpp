#include "channel_access.h"
#include "common.h"
#include "gentest/harness.h"
#include "gentest/notification_linux.h"
#include "process_signal.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <csignal>
#include <cstdio>
#include <deque>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <poll.h>
#include <set>
#include <spawn.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <thread>

extern char **environ;

namespace gentest::harness {
namespace {
using namespace detail;
using Clock = std::chrono::steady_clock;

auto remainingMilliseconds(Clock::time_point deadline) -> int {
    const auto now = Clock::now();
    if (deadline <= now) {
        return 0;
    }
    const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - now).count();
    return static_cast<int>(std::min(remaining, static_cast<decltype(remaining)>(std::numeric_limits<int>::max())));
}

auto exceptionMessage(const std::exception_ptr &error) -> std::string {
    try {
        std::rethrow_exception(error);
    } catch (const std::exception &failure) { return failure.what(); } catch (const assertion &failure) {
        return "failed assertion: " + failure.message();
    } catch (const gentest::detail::blocked_exception &blocked) {
        return blocked.reason();
    } catch (const gentest::detail::skip_exception &) { return "the test was skipped"; } catch (...) {
        return "non-standard exception";
    }
}

// Gentest uses these exceptions to end a test. The runner reports each of them
// as that outcome, not as an unexpected error.
auto endsTest(const std::exception_ptr &error) -> bool {
    try {
        std::rethrow_exception(error);
    } catch (const failure &) { return true; } catch (const assertion &) {
        return true;
    } catch (const gentest::detail::blocked_exception &) { return true; } catch (const gentest::detail::skip_exception &) {
        return true;
    } catch (...) { return false; }
}

// The supervisor receives the topology and each command in one message.
template <class Encode> auto encodeMessage(const std::string &subject, const Encode &encode) -> std::string {
    try {
        return encode();
    } catch (const std::length_error &) {
        throw std::invalid_argument(subject + " exceeds the " + std::to_string(Channel::maxPayload) + "-byte channel payload");
    }
}

auto watchdogMessage(std::size_t program, const WatchdogFailure &failure) -> std::string {
    return "program " + std::to_string(program) + " watchdog subject " + std::to_string(failure.subject) + " (" + failure.label +
           "): " + (failure.detail.empty() ? "notification supervision failed" : failure.detail);
}

void wake(int fd) noexcept {
    const std::uint64_t one = 1;
    while (::write(fd, &one, sizeof(one)) < 0 && errno == EINTR) {}
}

void validateName(std::string_view name) {
    if (name.empty() || name.size() > 15 || name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != std::string_view::npos) {
        throw std::invalid_argument("\"" + std::string(name) +
                                    "\" is not a network name of 1 to 15 lowercase letters, digits or underscores");
    }
}

// Fill closed standard streams. Otherwise a session descriptor could take their
// numbers, and the runner's output would overwrite the control channel.
void reserveStandardDescriptors() {
    int descriptor;
    do {
        descriptor = ::open("/dev/null", O_RDWR | O_CLOEXEC);
        systemCheck(descriptor >= 0, "reserve standard descriptors");
    } while (descriptor <= STDERR_FILENO);
    ::close(descriptor);
}

// Find mistakes in names before anything starts.
void validateNames(const SessionSpec &spec) {
    const auto &topology = spec.topology;
    if (topology.nodes.empty() || topology.nodes.size() > 16) {
        throw std::invalid_argument("session requires 1 to 16 nodes");
    }
    std::set<std::string_view> nodes;
    for (const auto &node : topology.nodes) {
        validateName(node.name);
        if (!nodes.insert(node.name).second) {
            throw std::invalid_argument("duplicate node \"" + node.name + "\"");
        }
    }

    const auto requireNode = [&](const std::string &name, const std::string &user) {
        if (!nodes.contains(name)) {
            throw std::invalid_argument(user + " names unknown node \"" + name + "\"");
        }
    };
    for (const auto &link : topology.links) {
        for (const auto *end : {&link.left, &link.right}) {
            requireNode(end->node, "link");
            validateName(end->interface);
        }
    }
    for (const auto &route : topology.routes) {
        requireNode(route.node, "route");
    }
    for (const auto &nat : topology.nats) {
        requireNode(nat.node, "NAT");
        validateName(nat.insideInterface);
        validateName(nat.outsideInterface);
    }
    for (std::size_t i = 0; i != spec.programs.size(); ++i) {
        requireNode(spec.programs[i].node, "program " + std::to_string(i));
    }
}

auto encode(const Topology &topology) -> std::string {
    Writer writer;
    writer.number(static_cast<unsigned>(Command::configure));
    writer.number(static_cast<unsigned>(topology.nodes.size()));
    for (const auto &node : topology.nodes) {
        writer.text(node.name);
        writer.number(node.ipv4Forwarding);
        writer.number(node.ipv6Forwarding);
        writer.text(node.bridgeAddress);
    }
    writer.number(static_cast<unsigned>(topology.links.size()));
    for (const auto &link : topology.links) {
        for (const auto &end : {link.left, link.right}) {
            writer.text(end.node);
            writer.text(end.interface);
            writer.text(end.address);
        }
    }
    writer.number(static_cast<unsigned>(topology.routes.size()));
    for (const auto &route : topology.routes) {
        writer.text(route.node);
        writer.text(route.destination);
        writer.text(route.gateway);
    }
    writer.number(static_cast<unsigned>(topology.nats.size()));
    for (const auto &nat : topology.nats) {
        writer.text(nat.node);
        writer.text(nat.insideInterface);
        writer.text(nat.outsideInterface);
    }
    return writer.bytes;
}
void validateDescriptor(int fd, bool output) {
    if (fd < 0) {
        throw std::invalid_argument("invalid borrowed descriptor");
    }
    if (::fcntl(fd, F_GETFD) < 0) {
        throw std::invalid_argument("borrowed descriptor " + std::to_string(fd) + " is not open");
    }
    if (output) {
        struct stat info{};
        systemCheck(::fstat(fd, &info) == 0, "inspect redirected output");
        const int flags = ::fcntl(fd, F_GETFL);
        systemCheck(flags >= 0, "inspect output access mode");
        const auto bits = static_cast<unsigned>(flags);
        if (!S_ISREG(info.st_mode) || (bits & unsigned{O_ACCMODE}) == unsigned{O_RDONLY} || (bits & unsigned{O_PATH})) {
            throw std::invalid_argument("redirected output requires a writable regular file");
        }
    }
}

auto encodeProgram(const std::vector<Program> &programs, std::size_t index, std::vector<int> &sources) -> std::string {
    const auto &program = programs[index];
    const auto  count   = programs.size();
    if (program.command.empty() || program.command.front().empty() || program.command.size() > Channel::maxPayload / 4 ||
        program.extraEnvironment.size() > Channel::maxPayload / 8 || program.inheritedFds.size() > maxInheritedFds) {
        throw std::invalid_argument("invalid program arguments, environment or descriptor count");
    }
    const auto &workingDirectory = program.workingDirectory.native();
    if (program.node.find('\0') != std::string::npos || workingDirectory.find('\0') != std::string::npos) {
        throw std::invalid_argument("NUL in program node or working directory");
    }
    Writer writer;
    writer.number(static_cast<unsigned>(Command::launch));
    writer.number(static_cast<unsigned>(index));
    writer.text(program.node);
    writer.number(static_cast<unsigned>(program.command.size()));
    for (const auto &argument : program.command) {
        if (argument.find('\0') != std::string::npos) {
            throw std::invalid_argument("NUL in program argument");
        }
        writer.text(argument);
    }
    writer.number(static_cast<unsigned>(program.extraEnvironment.size()));
    for (const auto &[key, value] : program.extraEnvironment) {
        if (key.empty() || key.find_first_of(std::string_view("=\0", 2)) != std::string::npos || value.find('\0') != std::string::npos ||
            key == "GENTEST_HARNESS_CHANNEL") {
            throw std::invalid_argument("invalid child environment");
        }
        writer.text(key);
        writer.text(value);
    }
    writer.text(workingDirectory);

    // Commands refer only to validated slots, never to borrowed caller fd numbers.
    auto sourceIndex = [&](int fd, bool output) {
        validateDescriptor(fd, output);
        writer.number(static_cast<unsigned>(sources.size()));
        sources.push_back(fd);
    };
    int              highest = 8 + 3 * static_cast<int>(index);
    std::vector<int> targets;
    writer.number(static_cast<unsigned>(program.inheritedFds.size()));
    for (const auto &mapping : program.inheritedFds) {
        validateTarget(mapping.target, count);
        if (std::ranges::find(targets, mapping.target) != targets.end()) {
            throw std::invalid_argument("duplicate child descriptor target");
        }
        targets.push_back(mapping.target);
        highest = std::max(highest, mapping.target);
        sourceIndex(mapping.source, false);
        writer.number(static_cast<unsigned>(mapping.target));
    }
    for (const auto &fd : {program.standardOutputFd, program.standardErrorFd}) {
        writer.number(fd.has_value());
        if (fd) {
            sourceIndex(*fd, true);
        }
    }
    const Limits limits{program.limits.coreBytes, program.limits.openFiles, program.limits.fileBytes, program.limits.cpuSeconds};
    validateLimits(limits, highest);
    for (const auto &limit : limits) {
        writer.number(limit.has_value());
        if (limit) {
            writer.wideNumber(*limit);
        }
    }
    return writer.bytes;
}
auto response(const Message &message) -> Message {
    Reader     reader{message.payload};
    const auto ok    = reader.number();
    auto       value = reader.text();
    reader.end();
    if (!ok) {
        throw std::runtime_error(value);
    }
    return {.tag = message.tag, .payload = std::move(value)};
}
auto programStatus(const Message &message) -> ProgramStatus {
    Reader        reader{message.payload};
    ProgramStatus status;
    auto         &result = status.result;

    // A running program keeps the default exit, so its result is no success yet.
    switch (static_cast<Outcome>(reader.number())) {
    case Outcome::running: status.running = true; break;
    case Outcome::exited: result.exit = ProcessExit::exited; break;
    case Outcome::signaled: result.exit = ProcessExit::signaled; break;
    case Outcome::launchFailed: result.exit = ProcessExit::launchFailed; break;
    default: throw std::runtime_error("invalid program outcome");
    }
    result.ready      = result.exit != ProcessExit::launchFailed;
    result.status     = reader.number();
    result.diagnostic = reader.text();
    for (auto *output : {&result.standardOutput, &result.standardError}) {
        output->bytes     = reader.text();
        output->truncated = reader.number() != 0;
    }
    reader.end();
    return status;
}

auto describeRun(bool timedOut, const std::exception_ptr &workError, const std::exception_ptr &cleanupError) -> std::string {
    std::string result = timedOut ? "session work deadline expired" : "session run failed";
    if (workError) {
        result += "; work: " + exceptionMessage(workError);
    }
    if (cleanupError) {
        result += "; cleanup: " + exceptionMessage(cleanupError);
    }
    return result;
}
} // namespace

SessionRunError::SessionRunError(bool timedOut, std::exception_ptr workError, std::exception_ptr cleanupError)
    : std::runtime_error(describeRun(timedOut, workError, cleanupError)), timedOut_(timedOut), workError_(std::move(workError)),
      cleanupError_(std::move(cleanupError)) {}

void detail::SessionRunOutcome::report() const {
    if (!timedOut && !cleanupError && workError && endsTest(workError)) {
        std::rethrow_exception(workError);
    }
    if (timedOut || workError || cleanupError) {
        throw SessionRunError(timedOut, workError, cleanupError);
    }
}

struct Session::Impl {
    struct Operation {
        std::optional<std::size_t>                       programIndex;
        std::uint32_t                                    request{};
        std::stop_token                                  stop;
        std::optional<Clock::time_point>                 deadline;
        std::function<void(Message, std::exception_ptr)> complete;
    };
    SessionSpec                                     spec;
    std::unique_ptr<Channel>                        control;
    std::vector<Fd>                                 retained;
    std::string                                     topologyCommand;
    std::vector<std::string>                        launchCommands;
    std::vector<Channel>                            channels;
    Fd                                              notification, liveness, process, namespaceProcess, emergency;
    pid_t                                           pid{-1};
    std::mutex                                      mutex;
    std::vector<std::shared_ptr<Operation>>         operations;
    std::map<std::uint32_t, std::optional<Message>> replies;
    // Commands wait here, in order, while the supervisor has not drained the
    // bounded control queue. Guarded by mutex; flushed by senders and the monitor.
    std::deque<Message> outbox;
    std::uint32_t       sequence{};
    std::exception_ptr  failure;
    bool                closing{};
    // The first shutdown request. The supervisor exits after answering it.
    std::optional<std::uint32_t>     shutdownRequest;
    bool                             shutdownAcknowledged{};
    std::thread                      monitor;
    std::optional<Clock::time_point> cleanupDeadline;
    std::exception_ptr               cleanupFailure;
    // Collection has one owner even when a progress monitor initiates teardown
    // concurrently with an explicit stop or destruction.
    std::mutex                                           collectionMutex;
    Fd                                                   watchdogStop;
    std::thread                                          cleanupWorker;
    std::atomic<bool>                                    cleanupWorkerExit{};
    std::vector<std::optional<LinuxNotificationChannel>> notificationChannels;
    std::vector<std::shared_ptr<WatchdogMonitor>>        watchdogs;
    std::vector<ProducerIdentity>                        producerIdentities;
    std::exception_ptr                                   watchdogFailure;

    void prepareWatchdogs() {
        static std::atomic<std::uint64_t> nextSession{1};
        const auto                        generation = nextSession.fetch_add(1);
        if (!generation) {
            throw std::overflow_error("notification session identities exhausted");
        }
        notificationChannels.resize(spec.programs.size());
        watchdogs.resize(spec.programs.size());
        producerIdentities.resize(spec.programs.size());
        for (std::size_t i = 0; i < spec.programs.size(); ++i) {
            auto &program = spec.programs[i];
            if (!program.watchdog) {
                if (program.notificationObserver) {
                    throw std::invalid_argument("a notification observer requires a watchdog");
                }
                continue;
            }
            WatchdogModel validation(*program.watchdog);
            if (validation.failure() || program.inheritedFds.size() > maxInheritedFds - 2) {
                throw std::invalid_argument("invalid program watchdog configuration or descriptor capacity");
            }
            for (const auto &[key, value] : program.extraEnvironment) {
                if (key == "GENTEST_NOTIFY_FDS" || key == "GENTEST_NOTIFY_ID") {
                    throw std::invalid_argument("notification environment is owned by the session");
                }
            }
            const auto descriptors = notificationChannels[i].emplace(LinuxNotificationChannel::create()).producer();
            const auto identity    = ProducerIdentity{.id = static_cast<std::uint64_t>(i + 1), .generation = generation};
            producerIdentities[i]  = identity;
            auto target            = runnerDescriptor(spec.programs.size()) + 1;
            auto mapDescriptor     = [&](int source) {
                while (std::ranges::any_of(program.inheritedFds, [&](const auto &mapping) { return mapping.target == target; })) {
                    ++target;
                }
                validateTarget(target, spec.programs.size());
                program.inheritedFds.push_back({.source = source, .target = target});
                return target++;
            };
            const auto socketTarget = mapDescriptor(descriptors.socket);
            const auto faultTarget  = mapDescriptor(descriptors.fault);
            program.extraEnvironment.emplace("GENTEST_NOTIFY_FDS", std::to_string(socketTarget) + "," + std::to_string(faultTarget));
            program.extraEnvironment.emplace("GENTEST_NOTIFY_ID", std::to_string(identity.id) + "," + std::to_string(identity.generation));
        }
    }

    void startCleanupWorker() {
        if (std::ranges::none_of(spec.programs, [](const auto &program) { return program.watchdog.has_value(); })) {
            return;
        }
        watchdogStop.reset(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
        systemCheck(watchdogStop.value >= 0, "watchdog cleanup eventfd");
        cleanupWorker = std::thread([this] {
            pollfd pending{.fd = watchdogStop.value, .events = POLLIN, .revents = 0};
            for (;;) {
                int result;
                do {
                    result = ::poll(&pending, 1, -1);
                } while (result < 0 && errno == EINTR);
                if (cleanupWorkerExit.load()) {
                    return;
                }
                std::uint64_t count{};
                while (::read(watchdogStop.value, &count, sizeof(count)) < 0 && errno == EINTR) {}
                try {
                    auto limit = Clock::now() + std::chrono::seconds(2);
                    {
                        std::lock_guard lock(mutex);
                        if (cleanupDeadline) {
                            limit = std::min(limit, *cleanupDeadline);
                        }
                        if (!watchdogFailure) {
                            for (std::size_t i = 0; i < watchdogs.size(); ++i) {
                                if (watchdogs[i]) {
                                    const auto outcome = watchdogs[i]->outcome();
                                    if (outcome.failure) {
                                        watchdogFailure = std::make_exception_ptr(std::runtime_error(watchdogMessage(i, *outcome.failure)));
                                        break;
                                    }
                                }
                            }
                            if (!watchdogFailure) {
                                watchdogFailure = std::make_exception_ptr(std::runtime_error("program watchdog requested session cleanup"));
                            }
                        }
                        if (!failure) {
                            failure = watchdogFailure;
                        }
                        liveness.reset();
                    }
                    wake(notification.value);
                    closeUntil(limit);
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (...) {
                    // closeUntil retains physical collection failures for the
                    // explicit stop path; the worker must never terminate.
                }
                return;
            }
        });
    }

    void armWatchdog(std::size_t index) {
        const auto &watchdog = spec.programs[index].watchdog;
        auto       &channel  = notificationChannels[index];
        if (!watchdog || !channel) {
            return;
        }
        WatchdogMonitorOptions options;
        {
            std::lock_guard lock(mutex);
            if (cleanupDeadline) {
                const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(*cleanupDeadline - Clock::now());
                if (remaining <= std::chrono::milliseconds(1)) {
                    throw std::runtime_error("cleanup deadline expired before watchdog registration");
                }
                options.shutdownCutoff = std::min(options.shutdownCutoff, remaining);
                options.shutdownGrace  = std::min(options.shutdownGrace, options.shutdownCutoff - std::chrono::milliseconds(1));
            }
        }
        auto watcher = std::make_shared<WatchdogMonitor>(channel->releaseMonitor(), producerIdentities[index], *watchdog,
                                                         spec.programs[index].notificationObserver, options);
        watcher->setProcessOwner(namespaceProcess.value, watchdogStop.value);
        {
            std::lock_guard lock(mutex);
            watchdogs[index] = watcher;
        }
        watcher->start();
    }

    void finishWatchdog(std::size_t index) {
        std::lock_guard lock(mutex);
        auto           &channel = notificationChannels[index];
        if (watchdogs[index] && channel) {
            // The namespace and launcher retain copies of the producer socket.
            // End its stream after the service exits so queued records precede EOF.
            systemCheck(::shutdown(channel->producer().socket, SHUT_WR) == 0, "finish program notification channel");
            channel.reset();
            watchdogs[index]->finish();
        }
    }

    void disarmWatchdogs() {
        std::lock_guard lock(mutex);
        for (std::size_t i = 0; i < watchdogs.size(); ++i) {
            // Acknowledged programs already owe a final verdict, even when the
            // owner immediately stops the remaining programs.
            if (watchdogs[i] && notificationChannels[i]) {
                watchdogs[i]->disarm();
            }
        }
    }

    void settleWatchdogs() {
        // Concurrent stop callers share one join owner, just as they share the
        // physical collector. Never join a monitor twice concurrently.
        std::lock_guard collectionLock(collectionMutex);

        // Normal stop waits for the notification verdict as well as physical
        // collection. The cleanup worker may not have consumed its wake yet.
        for (std::size_t i = 0; i < watchdogs.size(); ++i) {
            std::shared_ptr<WatchdogMonitor> watcher;
            {
                std::lock_guard lock(mutex);
                watcher = watchdogs[i];
            }
            if (!watcher) {
                continue;
            }
            watcher->finish();
            watcher->close();
            const auto outcome = watcher->outcome();
            if (outcome.failure) {
                std::lock_guard lock(mutex);
                if (!watchdogFailure) {
                    watchdogFailure = std::make_exception_ptr(std::runtime_error(watchdogMessage(i, *outcome.failure)));
                }
            }
        }
    }

    explicit Impl(SessionSpec value, std::optional<Clock::time_point> deadline = {}) : spec(std::move(value)), cleanupDeadline(deadline) {
        if (deadline && *deadline <= Clock::now()) {
            throw std::runtime_error("session cleanup deadline exceeded before startup");
        }
        if (spec.programs.size() > 16) {
            throw std::invalid_argument("session supports at most 16 programs");
        }
        if (spec.supervisor.empty()) {
            throw std::invalid_argument("set SessionSpec::supervisor or define GENTEST_HARNESS_SUPERVISOR");
        }
        validateNames(spec);
        topologyCommand = encodeMessage("the topology", [&] { return encode(spec.topology); });
        reserveStandardDescriptors();
        prepareWatchdogs();

        // Validate every program and complete encoded command before allocating
        // infrastructure or starting the supervisor. Snapshot borrowed fds first.
        std::vector<int> sources;
        for (std::size_t i = 0; i != spec.programs.size(); ++i) {
            launchCommands.push_back(
                encodeMessage("program " + std::to_string(i), [&] { return encodeProgram(spec.programs, i, sources); }));
        }
        for (int source : sources) {
            Fd fd(::fcntl(source, F_DUPFD_CLOEXEC, 3));
            systemCheck(fd.value >= 0, "retain borrowed program descriptor");
            retained.push_back(std::move(fd));
        }
        control = std::make_unique<Channel>(ChannelAccess::create());
        notification.reset(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
        systemCheck(notification.value >= 0, "session eventfd");
        for (std::size_t i = 0; i != spec.programs.size(); ++i) {
            channels.push_back(ChannelAccess::create());
        }
        int life[2];
        systemCheck(::pipe2(life, O_CLOEXEC) == 0, "session liveness pipe");
        Fd input(life[0]);
        liveness.reset(life[1]);

        // A forked child can retain the liveness writer after the runner dies.
        // Pass the runner's identity separately so such copies cannot hide exit.
        Fd runner(static_cast<int>(::syscall(SYS_pidfd_open, ::getpid(), 0)));
        systemCheck(runner.value >= 0, "runner pidfd_open");

        // Copy sources above the complete destination range before adding dup2
        // actions. This avoids overwriting another channel's source descriptor.
        int firstScratch = runnerDescriptor(channels.size()) + 1 + static_cast<int>(retained.size());
        for (const auto &program : spec.programs) {
            for (const auto &mapping : program.inheritedFds) {
                firstScratch = std::max(firstScratch, mapping.target + 1);
            }
        }
        std::vector<Fd> inherited;
        auto            retain = [&](int source) {
            Fd fd(::fcntl(source, F_DUPFD_CLOEXEC, firstScratch));
            systemCheck(fd.value >= 0, "retain inherited descriptor");
            inherited.push_back(std::move(fd));
        };
        for (int fd : ChannelAccess::descriptors(*control)) {
            retain(fd);
        }
        for (const auto &channel : channels) {
            for (int fd : ChannelAccess::descriptors(channel)) {
                retain(fd);
            }
        }
        retain(runner.value);
        for (const auto &fd : retained) {
            retain(fd.value);
        }
        retain(input.value);
        struct stat original{};
        systemCheck(::stat("/proc/self/ns/net", &original) == 0, "inspect original network namespace");
        std::vector<std::string> arguments{"unshare",
                                           "--user",
                                           "--map-root-user",
                                           "--net",
                                           "--pid",
                                           "--fork",
                                           "--kill-child=KILL",
                                           "--mount-proc",
                                           spec.supervisor.native(),
                                           std::to_string(channels.size()),
                                           std::to_string(original.st_ino),
                                           std::to_string(retained.size())};
        if (deadline) {
            arguments.push_back(std::to_string(std::chrono::duration_cast<std::chrono::nanoseconds>(deadline->time_since_epoch()).count()));
        }
        std::vector<char *> argv;
        argv.reserve(arguments.size() + 1);
        argv.reserve(arguments.size());
        for (auto &argument : arguments) {
            argv.push_back(argument.data());
        }
        argv.push_back(nullptr);

        // Leave one descriptor available for namespace discovery if later
        // startup or cleanup reaches the process's descriptor limit.
        emergency.reset(::fcntl(notification.value, F_DUPFD_CLOEXEC, 3));
        systemCheck(emergency.value >= 0, "reserve cleanup descriptor");

        posix_spawn_file_actions_t actions;
        int                        error = ::posix_spawn_file_actions_init(&actions);
        if (error) {
            throw std::system_error(error, std::generic_category(), "spawn actions");
        }
        for (std::size_t i = 0; i + 1 < inherited.size() && !error; ++i) {
            error = ::posix_spawn_file_actions_adddup2(&actions, inherited[i].value, 3 + static_cast<int>(i));
        }
        if (!error) {
            error = ::posix_spawn_file_actions_adddup2(&actions, inherited.back().value, STDIN_FILENO);
        }
        if (!error) {
            error = ::posix_spawn_file_actions_addclosefrom_np(&actions,
                                                               runnerDescriptor(channels.size()) + 1 + static_cast<int>(retained.size()));
        }
        if (!error) {
            // The supervisor and its descendants need a fresh signal mask and
            // default actions, whatever the test process blocks or ignores.
            posix_spawnattr_t attributes;
            error = ::posix_spawnattr_init(&attributes);
            if (!error) {
                sigset_t mask{};
                if (::sigemptyset(&mask) != 0) {
                    error = errno;
                }
                if (!error) {
                    error = ::posix_spawnattr_setsigmask(&attributes, &mask);
                }
                if (!error) {
                    ::sigfillset(&mask);
                    error = ::posix_spawnattr_setsigdefault(&attributes, &mask);
                }
                if (!error) {
                    error = ::posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
                }
                if (!error) {
                    // Validation and descriptor retention also consume the same
                    // budget; never spawn after its cleanup boundary has passed.
                    error = deadline && *deadline <= Clock::now()
                                ? ETIMEDOUT
                                : ::posix_spawnp(&pid, argv[0], &actions, &attributes, argv.data(), environ);
                }
                ::posix_spawnattr_destroy(&attributes);
            }
        }
        ::posix_spawn_file_actions_destroy(&actions);
        if (error) {
            throw std::system_error(error, std::generic_category(), "start rootless supervisor");
        }

        // The supervisor has its own copies. Ours would delay end-of-file.
        retained.clear();
        process.reset(static_cast<int>(::syscall(SYS_pidfd_open, pid, 0)));
        try {
            systemCheck(process.value >= 0, "supervisor pidfd_open");
            monitor = std::thread([this] { run(); });
        } catch (...) {
            const auto workFailure = std::current_exception();
            try {
                closeUntil(cleanupDeadline.value_or(Clock::now() + std::chrono::seconds(5)));
            } catch (...) { throw SessionRunError(false, workFailure, std::current_exception()); }
            std::rethrow_exception(workFailure);
        }
    }

    ~Impl() {
        close();
        cleanupWorkerExit.store(true);
        if (watchdogStop.value >= 0) {
            wake(watchdogStop.value);
        }
        if (cleanupWorker.joinable()) {
            cleanupWorker.join();
        }
        for (auto &watcher : watchdogs) {
            if (watcher) {
                watcher->finish();
                watcher->close();
            }
        }
    }

    auto signalWrapper(int signal) const noexcept -> int {
        long result;
        do {
            result = process.value >= 0 ? ::syscall(SYS_pidfd_send_signal, process.value, signal, nullptr, 0) : ::kill(pid, signal);
        } while (result < 0 && errno == EINTR);
        return result < 0 && errno != ESRCH ? errno : 0;
    }

    auto captureStoppedNamespace(pid_t &anchoredChild) noexcept -> int {
        anchoredChild = -1;
        if (namespaceProcess.value >= 0) {
            return 0;
        }

        // The stopped, unreaped wrapper cannot fork or reap this sole child,
        // so its pid remains anchored until pidfd_open obtains stable identity.
        // Discovery and pidfd_open share the emergency slot sequentially.
        emergency.reset();
        std::array<char, 96> path{};
        const auto           length =
            std::snprintf(path.data(), path.size(), "/proc/%ld/task/%ld/children", static_cast<long>(pid), static_cast<long>(pid));
        if (length < 0 || static_cast<std::size_t>(length) >= path.size()) {
            return EOVERFLOW;
        }
        int descriptor;
        do {
            descriptor = ::open(path.data(), O_RDONLY | O_CLOEXEC);
        } while (descriptor < 0 && errno == EINTR);
        Fd children(descriptor);
        if (children.value < 0) {
            return errno;
        }
        std::array<char, 64> bytes{};
        ssize_t              size;
        do {
            size = ::read(children.value, bytes.data(), bytes.size());
        } while (size < 0 && errno == EINTR);
        if (size < 0) {
            return errno;
        }
        if (size == 0) {
            // Partial startup may be stopped before unshare forks PID 1.
            return 0;
        }

        pid_t      child{};
        const auto end     = bytes.data() + size;
        auto [next, error] = std::from_chars(bytes.data(), end, child);
        while (next != end && *next == ' ') {
            ++next;
        }
        if (error != std::errc{} || child <= 0 || next != end) {
            return EPROTO;
        }
        anchoredChild = child;
        children.reset();
        do {
            descriptor = static_cast<int>(::syscall(SYS_pidfd_open, child, 0));
        } while (descriptor < 0 && errno == EINTR);
        namespaceProcess.reset(descriptor);
        return namespaceProcess.value < 0 ? errno : 0;
    }

    void retainNamespaceProcess() {
        const auto stopError = signalWrapper(SIGSTOP);
        if (stopError) {
            throw std::system_error(stopError, std::generic_category(), "stop supervisor wrapper for collection");
        }

        int   status{};
        pid_t waited;
        do {
            waited = ::waitpid(pid, &status, WUNTRACED);
        } while (waited < 0 && errno == EINTR);
        if (waited == pid && !WIFSTOPPED(status)) {
            pid = -1;
            throw std::runtime_error("rootless supervisor exited during startup");
        }
        if (waited != pid) {
            const auto error = errno;
            (void)signalWrapper(SIGCONT);
            throw std::system_error(error, std::generic_category(), "stop supervisor wrapper for collection");
        }
        pid_t      anchoredChild;
        const auto captureError = captureStoppedNamespace(anchoredChild);
        const auto resumeError  = signalWrapper(SIGCONT);
        if (captureError || resumeError) {
            throw std::system_error(captureError ? captureError : resumeError, std::generic_category(), "retain namespace supervisor");
        }
    }

    void close() noexcept {
        try {
            Clock::time_point limit;
            {
                std::lock_guard lock(mutex);
                limit = cleanupDeadline.value_or(Clock::now() + std::chrono::seconds(5));
            }
            disarmWatchdogs();
            closeUntil(limit);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // Destruction cannot report failure. Keep it available to an
            // explicit stop after another operation initiated cleanup.
        }
    }

    void closeUntil(Clock::time_point deadline) {
        std::lock_guard collectionLock(collectionMutex);
        {
            std::lock_guard lock(mutex);
            if (closing) {
                if (cleanupFailure) {
                    std::rethrow_exception(cleanupFailure);
                }
                return;
            }

            // Closing liveness requests supervisor cleanup even when its
            // control channel has failed or a startup request was cancelled.
            // The initial cleanup deadline remains a ceiling for every path.
            if (cleanupDeadline) {
                deadline = std::min(deadline, *cleanupDeadline);
            }
            cleanupDeadline = deadline;
            liveness.reset();
        }

        bool deadlineExceeded = deadline <= Clock::now();
        int  pollError{}, signalError{}, reapError{}, namespaceError{};
        if (pid > 0) {
            bool   namespaceCollected{};
            pid_t  anchoredChild{-1};
            pollfd pending{.fd = process.value, .events = POLLIN, .revents = 0};
            int    result = 0;
            if (process.value >= 0) {
                // Recompute from the absolute deadline after every interrupt.
                while (!deadlineExceeded) {
                    result = ::poll(&pending, 1, remainingMilliseconds(deadline));
                    if (result > 0 || (result < 0 && errno != EINTR)) {
                        break;
                    }
                    deadlineExceeded = deadline <= Clock::now();
                }
                if (result < 0 && errno != EINTR) {
                    pollError = errno;
                } else if (static_cast<unsigned>(pending.revents) & (unsigned{POLLERR} | unsigned{POLLNVAL})) {
                    pollError = EIO;
                }
            }
            deadlineExceeded = deadlineExceeded || deadline <= Clock::now();
            if (result <= 0 || pollError) {
                // Freeze the owned wrapper before discovering a partial-start
                // namespace. It must not fork or reap between discovery and
                // pidfd_open, nor exit before PID 1 collects its descendants.
                signalError = signalWrapper(SIGSTOP);
                if (!signalError) {
                    int   status{};
                    pid_t stopped;
                    do {
                        stopped = ::waitpid(pid, &status, WUNTRACED);
                    } while (stopped < 0 && errno == EINTR);
                    if (stopped == pid && WIFSTOPPED(status)) {
                        namespaceError     = captureStoppedNamespace(anchoredChild);
                        namespaceCollected = !namespaceError && namespaceProcess.value < 0;
                    } else if (stopped == pid) {
                        pid = -1;
                    } else {
                        reapError = errno;
                    }
                }
            }

            if (namespaceProcess.value >= 0) {
                // PID 1 exit is the kernel's descendant collection boundary.
                // Killing only its unshare parent would release buffers early.
                pollfd init{.fd = namespaceProcess.value, .events = POLLIN, .revents = 0};
                int    state;
                do {
                    state = ::poll(&init, 1, 0);
                } while (state < 0 && errno == EINTR);
                if (state <= 0) {
                    long signalled;
                    do {
                        signalled = ::syscall(SYS_pidfd_send_signal, namespaceProcess.value, SIGKILL, nullptr, 0);
                    } while (signalled < 0 && errno == EINTR);
                    if (signalled < 0 && errno != ESRCH) {
                        namespaceError = errno;
                    }
                    do {
                        state = ::poll(&init, 1, -1);
                    } while (state < 0 && errno == EINTR);
                }
                if (state < 0 || !(static_cast<unsigned>(init.revents) & POLLIN)) {
                    namespaceError = state < 0 ? errno : EIO;
                } else {
                    namespaceCollected = true;
                }
            } else if (anchoredChild > 0) {
                // Descriptor exhaustion must not turn into wrapper-only KILL.
                // This PID is safe only while the unreaped wrapper is stopped;
                // let that wrapper reap PID 1 before collecting the wrapper.
                int signalled;
                do {
                    signalled = ::kill(anchoredChild, SIGKILL);
                } while (signalled < 0 && errno == EINTR);
                if (signalled < 0 && errno != ESRCH) {
                    namespaceError = errno;
                }
            }

            if (pid > 0 && (result <= 0 || pollError)) {
                // If discovery or observation failed, resume the owner and
                // block on its collection. Liveness is already closed. The
                // external watchdog handles a supervisor that cannot finish.
                const auto error = signalWrapper(namespaceCollected ? SIGKILL : SIGCONT);
                if (error) {
                    signalError = error;
                }
            }

            // A deadline bounds cooperative cleanup, not kernel reaping. Keep
            // ownership until the child is collected; callers need a watchdog
            // for a kernel wait that cannot make progress even after KILL.
            if (pid > 0) {
                pid_t reaped;
                do {
                    reaped = ::waitpid(pid, nullptr, 0);
                } while (reaped < 0 && errno == EINTR);
                // The kernel already reaped it if the test process ignores SIGCHLD.
                if (reaped != pid && errno != ECHILD) {
                    reapError = errno;
                }
                pid = -1;
            }
        }
        {
            std::lock_guard lock(mutex);
            closing = true;
        }
        wake(notification.value);
        if (monitor.joinable()) {
            monitor.join();
        }
        deadlineExceeded = deadlineExceeded || deadline <= Clock::now();

        // Report failures only after all monitor access and physical child
        // ownership have ended, so callers may safely release shared buffers.
        std::string errors;
        const auto  append = [&](const std::string &message) {
            if (!errors.empty()) {
                errors += "; ";
            }
            errors += message;
        };
        if (deadlineExceeded) {
            append("session cleanup deadline exceeded");
        }
        for (const auto &[error, operation] :
             {std::pair{pollError, "poll supervisor cleanup"}, std::pair{signalError, "signal supervisor wrapper"},
              std::pair{reapError, "reap supervisor"}, std::pair{namespaceError, "collect namespace supervisor"}}) {
            if (error) {
                append(std::system_error(error, std::generic_category(), operation).what());
            }
        }
        if (!errors.empty()) {
            cleanupFailure = std::make_exception_ptr(std::runtime_error(errors));
            std::rethrow_exception(cleanupFailure);
        }
    }

    // Caller holds mutex. Sends queued commands in order until the queue is full;
    // wakes the monitor to retry the remainder after the supervisor drains it.
    void flushOutbox() {
        while (!outbox.empty() && control->trySend(outbox.front())) {
            outbox.pop_front();
        }
        if (!outbox.empty()) {
            wake(notification.value);
        }
    }

    void retire(const std::shared_ptr<Operation> &operation) noexcept {
        std::lock_guard lock(mutex);
        std::erase(operations, operation);
        if (!operation->programIndex) {
            const auto reply  = replies.find(operation->request);
            const auto unsent = std::ranges::find_if(outbox, [&](const Message &queued) { return queued.tag == operation->request; });
            if (unsent != outbox.end()) {
                // The supervisor never saw this request, so there is nothing to cancel.
                outbox.erase(unsent);
            } else if (reply != replies.end() && !reply->second && !closing && !failure) {
                // A cancelled wait must also release its supervisor-side slot.
                // Late replies are harmless: the monitor discards unknown tags.
                try {
                    Writer writer;
                    writer.number(static_cast<unsigned>(Command::cancel));
                    writer.number(operation->request);
                    outbox.push_back({.tag = 0, .payload = std::move(writer.bytes)});
                    flushOutbox();
                } catch (...) {
                    failure = std::current_exception();
                    liveness.reset();
                }
            }
            replies.erase(operation->request);
        }
        wake(notification.value);
    }

    void run() noexcept {
        for (;;) {
            std::vector<pollfd>                descriptors{{.fd = notification.value, .events = POLLIN, .revents = 0}};
            std::vector<std::function<void()>> completions;
            bool                               stop = false;
            std::optional<Clock::time_point>   deadline;
            bool                               backlogged = false;
            {
                std::lock_guard lock(mutex);
                stop = closing;
                if (!failure) {
                    try {
                        // Observe exit before draining so the supervisor's final
                        // replies still complete their requests after it exits.
                        pollfd    exited{.fd = process.value, .events = POLLIN, .revents = 0};
                        const int exitStatus = ::poll(&exited, 1, 0);
                        systemCheck(exitStatus >= 0 || errno == EINTR, "poll supervisor exit");
                        flushOutbox();
                        while (auto message = control->tryReceive()) {
                            shutdownAcknowledged = shutdownAcknowledged || message->tag == shutdownRequest;
                            if (auto it = replies.find(message->tag); it != replies.end()) {
                                it->second = std::move(*message);
                            }
                        }
                        if (exitStatus == 1 && shutdownAcknowledged) {
                            throw std::runtime_error("session closed");
                        }
                        if (exitStatus == 1) {
                            throw std::runtime_error("rootless supervisor exited; check namespace/tool prerequisites and stderr");
                        }
                    } catch (const ChannelClosed &) {
                        failure = std::make_exception_ptr(std::runtime_error("supervisor control channel closed"));
                    } catch (...) { failure = std::current_exception(); }
                }
                for (auto it = operations.begin(); it != operations.end();) {
                    const auto             operation = *it;
                    std::optional<Message> result;
                    std::exception_ptr     error;
                    try {
                        if (operation->deadline && *operation->deadline <= Clock::now()) {
                            throw std::runtime_error("session cleanup deadline exceeded");
                        }
                        if (operation->stop.stop_requested()) {
                            throw async::operation_cancelled{};
                        }
                        if (operation->programIndex) {
                            result = channels.at(*operation->programIndex).tryReceive();
                        } else {
                            result = std::move(replies.at(operation->request));
                        }
                        if (!result && (failure || closing)) {
                            if (failure) {
                                std::rethrow_exception(failure);
                            }
                            throw std::runtime_error("session closed");
                        }
                    } catch (...) { error = std::current_exception(); }
                    if (result || error) {
                        completions.emplace_back([operation, message = result.value_or(Message{}), error]() mutable {
                            operation->complete(std::move(message), error);
                        });
                        it = operations.erase(it);
                    } else {
                        if (operation->deadline && (!deadline || *operation->deadline < *deadline)) {
                            deadline = operation->deadline;
                        }
                        if (operation->programIndex) {
                            descriptors.push_back(
                                {.fd = channels[*operation->programIndex].notificationFd(), .events = POLLIN, .revents = 0});
                        }
                        ++it;
                    }
                }
                if (!failure) {
                    descriptors.push_back({.fd = control->notificationFd(), .events = POLLIN, .revents = 0});
                    descriptors.push_back({.fd = process.value, .events = POLLIN, .revents = 0});
                }
                backlogged = !failure && !outbox.empty();
            }
            for (auto &complete : completions) {
                complete();
            }
            if (stop) {
                return;
            }
            // The supervisor does not signal freed queue space; retry queued commands shortly.
            auto timeout = deadline ? remainingMilliseconds(*deadline) : -1;
            if (backlogged && (timeout < 0 || timeout > 5)) {
                timeout = 5;
            }
            const auto result = ::poll(descriptors.data(), descriptors.size(), timeout);
            if (result < 0 && errno != EINTR) {
                std::lock_guard lock(mutex);
                failure = std::make_exception_ptr(std::system_error(errno, std::generic_category(), "session poll"));
            }
            if (descriptors[0].revents) {
                std::uint64_t value{};
                while (::read(notification.value, &value, sizeof(value)) < 0 && errno == EINTR) {}
            }
        }
    }
};

struct Session::Read {
    std::shared_ptr<Impl>                                      session;
    std::shared_ptr<Impl::Operation>                           operation;
    std::unique_ptr<std::stop_callback<std::function<void()>>> cancellation;
    async::continuation_handle                                 continuation;
    Message                                                    message;
    std::exception_ptr                                         error;
    std::optional<std::stop_token>                             stop;

    Read(std::shared_ptr<Impl> owner, std::optional<std::size_t> programIndex, std::uint32_t request = 0,
         std::optional<std::stop_token> overrideStop = {}, std::optional<Clock::time_point> deadline = {})
        : session(std::move(owner)), operation(std::make_shared<Impl::Operation>()), stop(std::move(overrideStop)) {
        operation->programIndex = programIndex;
        operation->request      = request;
        operation->deadline     = deadline;
    }
    Read(const Read &)                     = delete;
    auto operator=(const Read &) -> Read & = delete;
    ~Read() {
        continuation.cancel();
        cancellation.reset();
        session->retire(operation);
    }
    auto                          await_ready() const noexcept -> bool { return false; }
    template <class Promise> void await_suspend(std::coroutine_handle<Promise> handle) {
        continuation    = handle.promise().make_continuation();
        operation->stop = stop.value_or(continuation.stop_token());
        operation->complete =
            async::bind_continuation<Message, std::exception_ptr>(continuation, [this](Message value, std::exception_ptr failure) noexcept {
                message = std::move(value);
                error   = std::move(failure);
            });
        {
            std::lock_guard lock(session->mutex);
            if (session->closing) {
                throw std::logic_error("session closed");
            }
            if (operation->programIndex && std::any_of(session->operations.begin(), session->operations.end(),
                                                       [&](const auto &other) { return other->programIndex == operation->programIndex; })) {
                throw std::logic_error("one active receive per program is supported");
            }
            session->operations.push_back(operation);
        }
        cancellation = std::make_unique<std::stop_callback<std::function<void()>>>(operation->stop,
                                                                                   [owner = session] { wake(owner->notification.value); });
        wake(session->notification.value);
    }
    auto await_resume() -> Message {
        if (error) {
            std::rethrow_exception(error);
        }
        return std::move(message);
    }
};

Session::Session()                                        = default;
Session::~Session()                                       = default;
Session::Session(Session &&) noexcept                     = default;
auto Session::operator=(Session &&) noexcept -> Session & = default;

void Session::checkActive() const {
    if (!impl_) {
        throw std::logic_error("session not started");
    }
    std::lock_guard lock(impl_->mutex);
    if (impl_->watchdogFailure) {
        std::rethrow_exception(impl_->watchdogFailure);
    }
    if (impl_->closing) {
        throw std::logic_error("session closed");
    }
    if (impl_->failure) {
        std::rethrow_exception(impl_->failure);
    }
}

auto Session::request(std::string command, std::optional<std::stop_token> stop, std::optional<Clock::time_point> deadline)
    -> awaitable<Message> {
    checkActive();
    std::uint32_t tag;
    {
        std::lock_guard lock(impl_->mutex);
        if (impl_->sequence == std::numeric_limits<std::uint32_t>::max()) {
            throw std::overflow_error("session request identifiers exhausted");
        }
        tag = ++impl_->sequence;
        impl_->replies.emplace(tag, std::nullopt);

        // Only shutdown has a deadline.
        if (deadline && !impl_->shutdownRequest) {
            impl_->shutdownRequest = tag;
        }
    }
    Read pending{impl_, std::nullopt, tag, stop, deadline};
    {
        std::lock_guard lock(impl_->mutex);
        impl_->outbox.push_back({.tag = tag, .payload = std::move(command)});
        impl_->flushOutbox();
    }
    co_return response(co_await pending);
}
auto Session::start(SessionSpec spec) -> awaitable<Session> {
    Session session;
    session.impl_ = std::make_shared<Impl>(std::move(spec));
    (void)co_await session.request(std::move(session.impl_->topologyCommand));
    session.impl_->retainNamespaceProcess();
    session.impl_->startCleanupWorker();
    co_return std::move(session);
}
auto detail::SessionAccess::start(SessionSpec spec, Deadline cleanupDeadline) -> awaitable<Session> {
    if (cleanupDeadline <= Clock::now()) {
        throw std::runtime_error("session cleanup deadline exceeded before startup");
    }
    Session session;
    session.impl_ = std::make_shared<Session::Impl>(std::move(spec), cleanupDeadline);

    std::exception_ptr workFailure;
    try {
        (void)co_await session.request(std::move(session.impl_->topologyCommand));
        session.impl_->retainNamespaceProcess();
        session.impl_->startCleanupWorker();
    } catch (...) { workFailure = std::current_exception(); }
    if (workFailure) {
        try {
            co_await session.stopUntil(cleanupDeadline);
        } catch (...) { throw SessionRunError(false, workFailure, std::current_exception()); }
        std::rethrow_exception(workFailure);
    }
    co_return std::move(session);
}
auto Session::launch(std::size_t program) -> awaitable<> {
    checkActive();
    // The session may be moved while an operation is suspended.
    const auto impl    = impl_;
    auto       command = impl->launchCommands.at(program);
    try {
        (void)co_await request(std::move(command));
        impl->armWatchdog(program);
    } catch (...) {
        impl->close();
        throw;
    }
}
void Session::send(std::size_t program, const Message &message) {
    checkActive();
    impl_->channels.at(program).send(message);
}
auto Session::receive(std::size_t program) -> awaitable<Message> {
    checkActive();
    if (program >= impl_->channels.size()) {
        throw std::out_of_range("invalid program index");
    }
    co_return co_await Read{impl_, program};
}
auto Session::wait(std::size_t program) -> awaitable<ProcessResult> {
    checkActive();
    const auto impl = impl_;
    if (program >= impl->channels.size()) {
        throw std::out_of_range("invalid program index");
    }
    Writer writer;
    writer.number(static_cast<unsigned>(Command::wait));
    writer.number(static_cast<unsigned>(program));
    auto status = programStatus(co_await request(std::move(writer.bytes)));
    impl->finishWatchdog(program);
    co_return std::move(status.result);
}
auto Session::inspect(std::size_t program) -> awaitable<ProgramStatus> {
    checkActive();
    const auto impl = impl_;
    if (program >= impl->channels.size()) {
        throw std::out_of_range("invalid program index");
    }
    Writer writer;
    writer.number(static_cast<unsigned>(Command::inspect));
    writer.number(static_cast<unsigned>(program));
    auto status = programStatus(co_await request(std::move(writer.bytes)));
    if (!status.running) {
        impl->finishWatchdog(program);
    }
    co_return status;
}
auto Session::signal(std::size_t program, int signal) -> awaitable<SignalResult> {
    checkActive();
    const auto impl = impl_;
    if (program >= impl->channels.size()) {
        throw std::out_of_range("invalid program index");
    }
    validateSignal(signal);

    Writer writer;
    writer.number(static_cast<unsigned>(Command::signal));
    writer.number(static_cast<unsigned>(program));
    writer.number(static_cast<unsigned>(signal));
    const auto message = co_await request(std::move(writer.bytes));
    Reader     reader{message.payload};
    const auto sent = reader.number();
    reader.end();
    if (sent > 1) {
        throw std::runtime_error("invalid signal acknowledgement");
    }
    if (!sent) {
        impl->finishWatchdog(program);
    }
    co_return sent ? SignalResult::sent : SignalResult::alreadyExited;
}
auto Session::execute(std::string node, std::vector<std::string> arguments, std::string input) -> awaitable<std::string> {
    checkActive();
    if (std::ranges::none_of(impl_->spec.topology.nodes, [&](const Node &candidate) { return candidate.name == node; })) {
        throw std::invalid_argument("command names unknown node \"" + node + "\"");
    }
    if (arguments.empty() || (arguments[0] != "ip" && arguments[0] != "nft" && arguments[0] != "tc")) {
        throw std::invalid_argument("execute supports ip, nft and tc only");
    }
    if (std::ranges::any_of(arguments, [](const std::string &argument) { return argument.find('\0') != std::string::npos; })) {
        throw std::invalid_argument("NUL in command argument");
    }

    auto command = encodeMessage("the command", [&] {
        Writer writer;
        writer.number(static_cast<unsigned>(Command::execute));
        writer.text(node);
        writer.number(static_cast<unsigned>(arguments.size()));
        for (const auto &argument : arguments) {
            writer.text(argument);
        }
        writer.text(input);
        return writer.bytes;
    });
    co_return (co_await request(std::move(command))).payload;
}
auto Session::stop() -> awaitable<> { co_await stopUntil(Clock::now() + std::chrono::seconds(5)); }
auto Session::stopUntil(Deadline cleanupDeadline) -> awaitable<> {
    const auto impl = impl_;
    if (!impl) {
        co_return;
    }
    bool alreadyClosing;
    bool firstStop;
    {
        std::lock_guard lock(impl->mutex);
        firstStop      = !impl->shutdownRequest;
        alreadyClosing = impl->closing;
        if (impl->cleanupDeadline) {
            cleanupDeadline = std::min(cleanupDeadline, *impl->cleanupDeadline);
        }
    }

    impl->disarmWatchdogs();
    std::exception_ptr failure;
    try {
        if (alreadyClosing) {
            // Collection is serialized below, including a concurrent watchdog
            // shutdown whose monitor has stopped but whose join is unfinished.
        } else {
            if (cleanupDeadline <= Clock::now()) {
                throw std::runtime_error("session cleanup deadline exceeded");
            }
            Writer writer;
            writer.number(static_cast<unsigned>(Command::shutdown));
            writer.wideNumber(static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(cleanupDeadline.time_since_epoch()).count()));

            // Read uses an explicit token, so inherited cancellation cannot skip
            // cleanup. The monitor enforces this independent absolute deadline.
            (void)co_await request(std::move(writer.bytes), std::stop_token{}, cleanupDeadline);
        }
    } catch (...) {
        // The supervisor exits after answering the first request, so a later
        // one can fail. Collection below reports the result to every caller.
        if (firstStop) {
            failure = std::current_exception();
        }
    }
    try {
        impl->closeUntil(cleanupDeadline);
    } catch (...) {
        if (failure) {
            failure =
                std::make_exception_ptr(std::runtime_error(exceptionMessage(failure) + "; " + exceptionMessage(std::current_exception())));
        } else {
            failure = std::current_exception();
        }
    }
    impl->settleWatchdogs();
    if (!failure) {
        std::lock_guard lock(impl->mutex);
        // Watchdog cleanup can finish before the awaiting test resumes. Never
        // turn that terminal failure into a successful explicit stop.
        if (impl->watchdogFailure) {
            failure = impl->watchdogFailure;
        }
    }
    if (failure) {
        std::rethrow_exception(failure);
    }
}
} // namespace gentest::harness
