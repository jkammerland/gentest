#include "channel_access.h"
#include "common.h"
#include "process_signal.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <csignal>
#include <cstdlib>
#include <deque>
#include <exception>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <map>
#include <poll.h>
#include <sched.h>
#include <span>
#include <sstream>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <tuple>
#include <vector>

namespace {
using namespace gentest::harness;
using namespace gentest::harness::detail;
using namespace std::chrono_literals;
volatile std::sig_atomic_t interrupted = 0;
void                       interrupt(int) { interrupted = 1; }

void parentDeath(pid_t parent) {
    if (::prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || ::getppid() != parent) {
        ::_exit(125);
    }
}
auto pipePair() -> std::array<Fd, 2> {
    int fds[2];
    systemCheck(::pipe2(fds, O_CLOEXEC | O_NONBLOCK) == 0, "pipe2");
    return {Fd(fds[0]), Fd(fds[1])};
}
void inherit(int fd) { systemCheck(::fcntl(fd, F_SETFD, 0) == 0, "inherit descriptor"); }
void identifier(std::string_view text) {
    if (text.empty() || text.size() > 15 || text.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != std::string_view::npos) {
        throw std::runtime_error("network names require 1-15 lowercase letters, digits or underscores");
    }
}

struct OwnerExited : std::runtime_error {
    OwnerExited() : std::runtime_error("session owner exited") {}
};

struct OwnerWatch {
    Fd process;
    explicit OwnerWatch(unsigned programCount) : process(runnerDescriptor(programCount)) {
        systemCheck(::fcntl(process.value, F_SETFD, FD_CLOEXEC) == 0, "protect runner pidfd");
    }

    // The pipe detects session destruction; the pidfd detects runner death even
    // when an unrelated forked child still holds a copy of the pipe writer.
    void check() const {
        std::array<pollfd, 2> fds{
            {{.fd = STDIN_FILENO, .events = POLLHUP, .revents = 0}, {.fd = process.value, .events = POLLIN, .revents = 0}}};
        int result;
        do {
            result = ::poll(fds.data(), fds.size(), 0);
        } while (result < 0 && errno == EINTR);
        systemCheck(result >= 0, "poll session owner");
        for (const auto &fd : fds) {
            if (static_cast<unsigned>(fd.revents) & (static_cast<unsigned>(POLLERR) | static_cast<unsigned>(POLLNVAL))) {
                throw std::runtime_error("invalid session owner descriptor");
            }
        }
        if ((static_cast<unsigned>(fds[0].revents) & POLLHUP) ||
            (static_cast<unsigned>(fds[1].revents) & (static_cast<unsigned>(POLLIN) | static_cast<unsigned>(POLLHUP)))) {
            throw OwnerExited{};
        }
    }
};

// Program results carry both stream tails in one reply, so each keeps 1500 bytes.
constexpr std::size_t programOutputTail = 1500;
// A namespace command returns its stdout as the whole reply value, after the
// reply's status and length fields.
constexpr std::size_t commandOutputLimit = Channel::maxPayload - 8;

struct Child {
    pid_t       pid{-1};
    Fd          pidfd, output, error;
    std::string stdoutText, stderrText;
    std::size_t stdoutLimit{programOutputTail};
    bool        done{}, stdoutTruncated{}, stderrTruncated{};
    int         status{};

    // Why the executable could not run. Empty once it has replaced this process.
    std::string launchFailure;
};
using CleanupClock = std::chrono::steady_clock;

auto cleanupDeadline(std::uint64_t encoded) -> CleanupClock::time_point {
    if (encoded > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        throw std::invalid_argument("invalid session cleanup deadline");
    }
    return CleanupClock::time_point(
        std::chrono::duration_cast<CleanupClock::duration>(std::chrono::nanoseconds(static_cast<std::int64_t>(encoded))));
}

void append(Fd &fd, std::string &text, bool &truncated, std::size_t limit,
            CleanupClock::time_point deadline = CleanupClock::time_point::max()) {
    // Drain a snapshot so a continuously writing child cannot starve liveness
    // or cancellation. After waitpid, this includes all of that child's writes.
    int available{};
    systemCheck(::ioctl(fd.value, FIONREAD, &available) == 0, "inspect captured output");
    auto                   remaining = static_cast<std::size_t>(std::max(available, 1));
    std::array<char, 1024> buffer{};
    while (remaining) {
        if (CleanupClock::now() >= deadline) {
            throw std::runtime_error("session cleanup deadline expired while draining output");
        }
        const auto size = ::read(fd.value, buffer.data(), std::min(buffer.size(), remaining));
        if (size <= 0) {
            if (size == 0) {
                fd.reset();
            } else if (errno == EINTR) {
                continue;
            }
            return;
        }
        const auto count = static_cast<std::size_t>(size);
        remaining -= count;
        text.append(buffer.data(), count);
        if (text.size() > limit) {
            text.erase(0, text.size() - limit);
            truncated = true;
        }
    }
}
void collect(Child &child, CleanupClock::time_point deadline = CleanupClock::time_point::max()) {
    // Reap before draining, so an exit result includes the final writes. Pipes
    // may remain open in descendants; never wait for EOF to report this process.
    if (!child.done) {
        const auto result = ::waitpid(child.pid, &child.status, WNOHANG);
        systemCheck(result >= 0 || errno == EINTR, "waitpid child");
        child.done = result == child.pid;
    }
    if (child.output.value >= 0) {
        append(child.output, child.stdoutText, child.stdoutTruncated, child.stdoutLimit, deadline);
    }
    if (child.error.value >= 0) {
        append(child.error, child.stderrText, child.stderrTruncated, programOutputTail, deadline);
    }
}

// The first byte of a child's setup status. A closed pipe means that exec succeeded.
constexpr char setupFailed = 's', execFailed = 'e';

struct ProgramOptions {
    std::vector<std::pair<int, int>> mappings;
    std::optional<int>               output, error;
    Limits                           limits{};
};

auto spawn(const OwnerWatch &owner, int net, const std::vector<std::string> &arguments, std::string input,
           const std::vector<std::pair<std::string, std::string>> &environment = {}, const std::string &cwd = {},
           std::optional<ChannelDescriptors> channel = {}, const ProgramOptions &options = {}) -> Child {
    if (arguments.empty() || arguments[0].empty()) {
        throw std::runtime_error("empty executable");
    }
    for (const auto &argument : arguments) {
        if (argument.find('\0') != std::string::npos) {
            throw std::invalid_argument("NUL in program argument");
        }
    }
    if (cwd.find('\0') != std::string::npos) {
        throw std::invalid_argument("NUL in working directory");
    }
    for (const auto &[key, value] : environment) {
        if (key.empty() || key.find_first_of(std::string_view("=\0", 2)) != std::string::npos || value.find('\0') != std::string::npos ||
            key == "GENTEST_HARNESS_CHANNEL") {
            throw std::invalid_argument("invalid child environment");
        }
    }
    std::array<Fd, 2> out, err;
    if (!options.output) {
        out = pipePair();
    }
    if (!options.error) {
        err = pipePair();
    }
    Fd data(::memfd_create("gentest-command-input", MFD_CLOEXEC));
    systemCheck(data.value >= 0, "command input");
    systemCheck(::write(data.value, input.data(), input.size()) == static_cast<ssize_t>(input.size()), "write command input");
    systemCheck(::lseek(data.value, 0, SEEK_SET) == 0, "rewind command input");
    // Relocate every source, including stdio and channel identity mappings,
    // before any dup2. Targets may overlap the supervisor's descriptor table.
    auto mappings = options.mappings;
    mappings.emplace_back(data.value, STDIN_FILENO);
    mappings.emplace_back(options.output.value_or(out[1].value), STDOUT_FILENO);
    mappings.emplace_back(options.error.value_or(err[1].value), STDERR_FILENO);
    if (channel) {
        for (int fd : *channel) {
            mappings.emplace_back(fd, fd);
        }
    }
    int highest = STDERR_FILENO;
    for (const auto &[source, target] : mappings) {
        highest = std::max(highest, target);
    }
    validateLimits(options.limits, highest);
    std::vector<Fd> relocated;
    for (auto &[source, target] : mappings) {
        Fd fd(::fcntl(source, F_DUPFD_CLOEXEC, highest + 1));
        systemCheck(fd.value >= 0, "relocate child descriptor");
        source = fd.value;
        relocated.push_back(std::move(fd));
    }

    // A private exec-status pipe reports setup errors even when stderr is a file.
    // The parent watches owner exit and a deadline while waiting for exec.
    int statusPipe[2];
    systemCheck(::pipe2(statusPipe, O_CLOEXEC) == 0, "child setup status pipe");
    Fd setupRead(statusPipe[0]), setupWrite(statusPipe[1]);
    Fd setupCopy(::fcntl(setupWrite.value, F_DUPFD_CLOEXEC, highest + 1));
    systemCheck(setupCopy.value >= 0, "relocate child setup status");
    setupWrite         = std::move(setupCopy);
    const pid_t parent = ::getpid();
    const pid_t pid    = ::fork();
    systemCheck(pid >= 0, "fork helper child");
    if (pid == 0) {
        parentDeath(parent);
        setupRead.reset();
        bool attemptedExec = false;
        try {
            systemCheck(::signal(SIGTERM, SIG_DFL) != SIG_ERR && ::signal(SIGINT, SIG_DFL) != SIG_ERR, "reset child signals");
            systemCheck(::setpgid(0, 0) == 0, "child process group");
            if (net >= 0) {
                systemCheck(::setns(net, CLONE_NEWNET) == 0, "enter node namespace");
            }
            // The supervisor remains single-threaded. Infrastructure and
            // scratch descriptors close at exec; only selected mappings survive.
            systemCheck(::syscall(SYS_close_range, 3U, ~0U, CLOSE_RANGE_CLOEXEC) == 0, "close-on-exec child descriptors");
            for (const auto &[source, target] : mappings) {
                systemCheck(::dup2(source, target) >= 0, "map child descriptor");
            }
            relocated.clear();
            if (!options.output) {
                systemCheck(::fcntl(STDOUT_FILENO, F_SETFL, 0) == 0, "blocking child stdout");
            }
            if (!options.error) {
                systemCheck(::fcntl(STDERR_FILENO, F_SETFL, 0) == 0, "blocking child stderr");
            }
            if (!cwd.empty()) {
                systemCheck(::chdir(cwd.c_str()) == 0, "child working directory");
            }
            for (const auto &[key, value] : environment) {
                systemCheck(::setenv(key.c_str(), value.c_str(), 1) == 0, "set child environment");
            }
            if (channel) {
                std::string value;
                for (int descriptor : *channel) {
                    inherit(descriptor);
                    value += (value.empty() ? "" : ",") + std::to_string(descriptor);
                }
                systemCheck(::setenv("GENTEST_HARNESS_CHANNEL", value.c_str(), 1) == 0, "set channel environment");
            }
            std::vector<char *> argv;
            argv.reserve(arguments.size() + 1);
            argv.reserve(arguments.size());
            for (const auto &argument : arguments) {
                argv.push_back(const_cast<char *>(argument.c_str()));
            }
            argv.push_back(nullptr);
            // Apply only requested limits, after mapping descriptors and closing
            // scratch copies. Missing limits keep the inherited soft/hard pair.
            for (std::size_t i = 0; i != options.limits.size(); ++i) {
                if (const auto &requested = options.limits[i]) {
                    const auto   value = static_cast<rlim_t>(*requested);
                    const rlimit limit{.rlim_cur = value, .rlim_max = value};
                    systemCheck(::setrlimit(limitResources[i], &limit) == 0, "set child resource limit");
                }
            }
            attemptedExec = true;
            ::execvp(argv[0], argv.data());
            throw std::system_error(errno, std::generic_category(), "exec " + arguments[0]);
        } catch (const std::exception &failure) {
            // Write the log first, because the supervisor may kill this process as
            // soon as it has the report. A full log must not end it before that.
            (void)::signal(SIGXFSZ, SIG_IGN);
            ::dprintf(STDERR_FILENO, "%s\n", failure.what());
            ::dprintf(setupWrite.value, "%c%s", attemptedExec ? execFailed : setupFailed, failure.what());
            ::_exit(127);
        }
    }
    setupWrite.reset();
    std::string launchFailure;
    try {
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        for (;;) {
            owner.check();
            const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
            if (remaining <= 0 || interrupted) {
                throw std::runtime_error("child setup timed out/cancelled");
            }
            std::array<pollfd, 3> pending{{{.fd = setupRead.value, .events = POLLIN, .revents = 0},
                                           {.fd = STDIN_FILENO, .events = POLLHUP, .revents = 0},
                                           {.fd = owner.process.value, .events = POLLIN, .revents = 0}}};
            systemCheck(::poll(pending.data(), pending.size(), static_cast<int>(remaining)) >= 0 || errno == EINTR, "poll child setup");
            owner.check();
            if (pending[0].revents) {
                break;
            }
        }
        std::array<char, 1024> setupMessage{};
        ssize_t                setupSize;
        do {
            setupSize = ::read(setupRead.value, setupMessage.data(), setupMessage.size());
        } while (setupSize < 0 && errno == EINTR);
        systemCheck(setupSize >= 0, "read child setup status");
        if (setupSize > 0) {
            const std::string reason(setupMessage.data() + 1, static_cast<std::size_t>(setupSize) - 1);
            if (setupMessage[0] == setupFailed) {
                throw std::runtime_error("child setup failed: " + reason);
            }
            launchFailure = reason;
        }
    } catch (...) {
        ::kill(pid, SIGKILL);
        while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
        throw;
    }
    Child child;
    child.launchFailure = std::move(launchFailure);
    child.pid           = pid;
    child.pidfd.reset(static_cast<int>(::syscall(SYS_pidfd_open, pid, 0)));
    child.output = std::move(out[0]);
    child.error  = std::move(err[0]);
    if (child.pidfd.value < 0) {
        ::kill(pid, SIGKILL);
        ::waitpid(pid, nullptr, 0);
        throw std::runtime_error("pidfd_open unavailable");
    }
    return child;
}

void stopChildren(std::span<Child *> children, CleanupClock::time_point deadline) {
    const auto          grace = std::min(CleanupClock::now() + 1s, deadline);
    std::exception_ptr  failure;
    std::vector<pollfd> pending;
    pending.reserve(children.size() * 3);

    auto rememberFailure = [&] {
        if (!failure) {
            failure = std::current_exception();
        }
    };
    auto checkDeadline = [&] {
        if (CleanupClock::now() >= deadline && !failure) {
            failure = std::make_exception_ptr(std::runtime_error("session cleanup deadline expired"));
        }
    };
    auto signalAll = [&](int signal) {
        for (auto *child : children) {
            for (;;) {
                try {
                    submitSignal(child->pidfd.value, child->done, signal);
                    break;
                } catch (const std::system_error &error) {
                    if (error.code() == std::errc::interrupted) {
                        checkDeadline();
                        if (signal == SIGKILL || CleanupClock::now() < deadline) {
                            continue;
                        }
                    }
                    rememberFailure();
                    break;
                } catch (...) {
                    rememberFailure();
                    break;
                }
            }
        }
    };

    // Every process receives TERM before the first wait. Namespace keepers and
    // programs share this grace period, including during exception unwinding.
    signalAll(SIGTERM);
    checkDeadline();
    while (CleanupClock::now() < grace) {
        pending.clear();
        for (auto *child : children) {
            try {
                collect(*child, deadline);
            } catch (...) { rememberFailure(); }

            if (!child->done) {
                pending.push_back({.fd = child->pidfd.value, .events = POLLIN, .revents = 0});
                if (child->output.value >= 0) {
                    pending.push_back({.fd = child->output.value, .events = POLLIN, .revents = 0});
                }
                if (child->error.value >= 0) {
                    pending.push_back({.fd = child->error.value, .events = POLLIN, .revents = 0});
                }
            }
        }
        if (pending.empty()) {
            break;
        }

        // EINTR returns to this calculation; it never restarts the grace period.
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(grace - CleanupClock::now()).count();
        if (remaining <= 0) {
            break;
        }
        if (::poll(pending.data(), pending.size(), static_cast<int>(remaining)) < 0 && errno != EINTR) {
            try {
                systemCheck(false, "poll child cleanup");
            } catch (...) { rememberFailure(); }
            break;
        }
    }

    // Escalate the entire group before collecting any survivor. Reaping remains
    // mandatory after deadline expiry; that overrun is reported as failure.
    signalAll(SIGKILL);
    checkDeadline();
    for (auto *child : children) {
        if (!child->done) {
            pid_t result;
            int   waitError;
            bool  retry;
            do {
                result    = ::waitpid(child->pid, &child->status, 0);
                waitError = errno;
                retry     = result < 0 && waitError == EINTR;
                checkDeadline();
            } while (retry);
            try {
                if (result != child->pid) {
                    throw std::system_error(waitError, std::generic_category(), "reap child cleanup");
                }
                child->done = true;
            } catch (...) { rememberFailure(); }
        }
        // Descendants may retain a pipe writer. Drain only currently available
        // bytes; namespace PID 1 exit supplies the final descendant boundary.
        try {
            if (child->output.value >= 0) {
                append(child->output, child->stdoutText, child->stdoutTruncated, child->stdoutLimit, deadline);
            }
            if (child->error.value >= 0) {
                append(child->error, child->stderrText, child->stderrTruncated, programOutputTail, deadline);
            }
        } catch (...) { rememberFailure(); }
    }
    checkDeadline();
    if (failure) {
        std::rethrow_exception(failure);
    }
}

// The supervisor is PID 1 of its namespace, so orphaned descendants are
// reparented to it. Reap exited processes it does not own; owned programs and
// namespace keepers keep their statuses for collect() and stopChildren().
void reapOrphans(const std::vector<pid_t> &owned) {
    std::ifstream list("/proc/self/task/" + std::to_string(::getpid()) + "/children");
    pid_t         pid{};
    while (list >> pid) {
        if (std::ranges::find(owned, pid) != owned.end()) {
            continue;
        }
        while (::waitpid(pid, nullptr, WNOHANG) < 0 && errno == EINTR) {}
    }
}

void stopChild(Child &child) {
    std::array<Child *, 1> children{&child};
    stopChildren(children, CleanupClock::now() + 2s);
}
auto run(const OwnerWatch &owner, int net, std::vector<std::string> arguments, std::string input = {}) -> std::string {
    owner.check();
    auto child          = spawn(owner, net, arguments, std::move(input));
    child.stdoutLimit   = commandOutputLimit;
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    try {
        while (!child.done) {
            const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
            if (remaining <= 0 || interrupted) {
                throw std::runtime_error("namespace command timed out/cancelled: " + arguments[0]);
            }
            std::array<pollfd, 5> fds{{{.fd = child.pidfd.value, .events = POLLIN, .revents = 0},
                                       {.fd = child.output.value, .events = POLLIN, .revents = 0},
                                       {.fd = child.error.value, .events = POLLIN, .revents = 0},
                                       {.fd = STDIN_FILENO, .events = POLLHUP, .revents = 0},
                                       {.fd = owner.process.value, .events = POLLIN, .revents = 0}}};
            systemCheck(::poll(fds.data(), fds.size(), static_cast<int>(remaining)) >= 0 || errno == EINTR, "poll command");
            owner.check();
            collect(child);
        }
    } catch (...) {
        stopChild(child);
        throw;
    }
    // Success is the exit status. Stdout is the returned value, so a truncated
    // tail would be wrong data; stderr is diagnostic only.
    if (!WIFEXITED(child.status) || WEXITSTATUS(child.status) != 0) {
        const auto outcome = WIFEXITED(child.status) ? "exit status " + std::to_string(WEXITSTATUS(child.status))
                                                     : "signal " + std::to_string(WTERMSIG(child.status));
        const auto note    = child.stderrTruncated ? " (stderr truncated to its last " + std::to_string(programOutputTail) + " bytes)" : "";
        throw std::runtime_error("namespace command failed: " + arguments[0] + ": " + outcome + note + ": " + child.stderrText);
    }
    if (child.stdoutTruncated) {
        throw std::runtime_error("namespace command output exceeds " + std::to_string(commandOutputLimit) +
                                 " bytes and cannot be returned: " + arguments[0]);
    }
    return child.stdoutText;
}

struct Network {
    const OwnerWatch         &owner;
    std::map<std::string, Fd> nodes;
    std::vector<Child>        keepers;
    bool                      cleanupHandled{};
    explicit Network(const OwnerWatch &watch) : owner(watch) {}
    ~Network() {
        if (cleanupHandled) {
            return;
        }
        try {
            std::vector<Child *> remaining;
            remaining.reserve(keepers.size());
            for (auto &keeper : keepers) {
                remaining.push_back(&keeper);
            }
            stopChildren(remaining, CleanupClock::now() + 2s);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // Namespace PID 1 exit still kills and reaps every descendant.
        }
    }
    auto fd(const std::string &name) -> int { return nodes.at(name).value; }
    void node(const std::string &name, bool ipv4Forwarding, bool ipv6Forwarding, const std::string &bridge) {
        owner.check();
        identifier(name);
        if (nodes.contains(name)) {
            throw std::runtime_error("duplicate network node");
        }
        auto       ready  = pipePair();
        const auto parent = ::getpid();
        const auto pid    = ::fork();
        systemCheck(pid >= 0, "fork namespace keeper");
        if (pid == 0) {
            parentDeath(parent);
            if (::signal(SIGTERM, SIG_DFL) == SIG_ERR || ::signal(SIGINT, SIG_DFL) == SIG_ERR || ::unshare(CLONE_NEWNET) != 0 ||
                ::write(ready[1].value, "1", 1) != 1) {
                ::_exit(125);
            }
            for (;;) {
                ::pause();
            }
        }
        Child keeper;
        keeper.pid = pid;
        keeper.pidfd.reset(static_cast<int>(::syscall(SYS_pidfd_open, pid, 0)));
        if (keeper.pidfd.value < 0) {
            ::kill(pid, SIGKILL);
            while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
            throw std::runtime_error("namespace keeper pidfd_open failed");
        }
        keepers.push_back(std::move(keeper));
        std::array<pollfd, 3> pending{{{.fd = ready[0].value, .events = POLLIN, .revents = 0},
                                       {.fd = STDIN_FILENO, .events = POLLHUP, .revents = 0},
                                       {.fd = owner.process.value, .events = POLLIN, .revents = 0}}};
        const int             result = ::poll(pending.data(), pending.size(), 3000);
        owner.check();
        char byte{};
        if (result <= 0 || !(static_cast<unsigned>(pending[0].revents) & POLLIN) || ::read(ready[0].value, &byte, 1) != 1) {
            throw std::runtime_error("network namespace startup failed");
        }
        Fd descriptor(::open(("/proc/" + std::to_string(pid) + "/ns/net").c_str(), O_RDONLY | O_CLOEXEC));
        systemCheck(descriptor.value >= 0, "open network namespace");
        nodes.emplace(name, std::move(descriptor));
        run(owner, fd(name), {"ip", "link", "set", "dev", "lo", "up"});
        if (ipv4Forwarding) {
            run(owner, fd(name), {"sysctl", "-q", "-w", "net.ipv4.ip_forward=1"});
        }
        if (ipv6Forwarding) {
            run(owner, fd(name), {"sysctl", "-q", "-w", "net.ipv6.conf.all.forwarding=1"});
        }
        if (!bridge.empty()) {
            run(owner, fd(name), {"ip", "link", "add", "br0", "type", "bridge"});
            run(owner, fd(name), {"ip", "address", "add", bridge, "dev", "br0"});
            run(owner, fd(name), {"ip", "link", "set", "dev", "br0", "up"});
        }
    }
    void configure(Reader &reader) {
        const auto count = reader.number();
        if (count == 0 || count > 16 || !nodes.empty()) {
            throw std::runtime_error("topology requires 1-16 nodes and one configuration");
        }
        for (unsigned i = 0; i != count; ++i) {
            const auto name           = reader.text();
            const auto ipv4Forwarding = reader.number();
            const auto ipv6Forwarding = reader.number();
            const auto bridge         = reader.text();
            node(name, ipv4Forwarding != 0, ipv6Forwarding != 0, bridge);
        }
        const auto links = reader.number();
        for (unsigned i = 0; i != links; ++i) {
            const auto left = reader.text(), li = reader.text(), la = reader.text();
            const auto right = reader.text(), ri = reader.text(), ra = reader.text();
            identifier(li);
            identifier(ri);
            // Namespace descriptors remain open in the supervisor, so ip can
            // reference them without persistent names or host namespace mounts.
            const auto destination = "/proc/" + std::to_string(::getpid()) + "/fd/";
            run(owner, -1, {"ip", "link", "add", "vleft", "type", "veth", "peer", "name", "vright"});
            run(owner, -1, {"ip", "link", "set", "dev", "vleft", "netns", destination + std::to_string(fd(left))});
            run(owner, -1, {"ip", "link", "set", "dev", "vright", "netns", destination + std::to_string(fd(right))});
            for (const auto &[name, temporary, interface, address] :
                 {std::tuple{left, std::string("vleft"), li, la}, std::tuple{right, std::string("vright"), ri, ra}}) {
                run(owner, fd(name), {"ip", "link", "set", "dev", temporary, "name", interface});
                if (address.empty()) {
                    run(owner, fd(name), {"ip", "link", "set", "dev", interface, "master", "br0"});
                } else {
                    run(owner, fd(name), {"ip", "address", "add", address, "dev", interface});
                }
                run(owner, fd(name), {"ip", "link", "set", "dev", interface, "up"});
            }
        }
        const auto routes = reader.number();
        for (unsigned i = 0; i != routes; ++i) {
            const auto name = reader.text(), destination = reader.text(), gateway = reader.text();
            run(owner, fd(name), {"ip", "route", "add", destination, "via", gateway});
        }
        const auto nats = reader.number();
        for (unsigned i = 0; i != nats; ++i) {
            const auto name = reader.text(), insideInterface = reader.text(), outsideInterface = reader.text();
            identifier(insideInterface);
            identifier(outsideInterface);
            // Drop unmapped WAN traffic before conntrack confirmation. An
            // accepted packet to a closed gateway port can otherwise reserve
            // the reverse tuple and force a later hole punch to change ports.
            std::ostringstream rules;
            rules << "table ip gentest {\n"
                     "counter outbound {}\ncounter inbound {}\ncounter blocked {}\n"
                     "chain postrouting { type nat hook postrouting priority srcnat; oifname \""
                  << outsideInterface
                  << "\" masquerade; }\n"
                     "chain input { type filter hook input priority filter; ct state established,related accept;\n"
                     "iifname \""
                  << outsideInterface
                  << "\" counter name blocked drop; }\n"
                     "chain forward { type filter hook forward priority filter; policy drop;\n"
                     "iifname \""
                  << insideInterface << "\" oifname \"" << outsideInterface
                  << "\" counter name outbound accept\n"
                     "iifname \""
                  << outsideInterface << "\" oifname \"" << insideInterface
                  << "\" ct state established,related counter name inbound accept\n"
                     "counter name blocked drop\n}\n}\n";
            run(owner, fd(name), {"nft", "-f", "-"}, rules.str());
        }
        reader.end();
    }
};

auto processResult(const Child &child) -> std::string {
    auto outcome = Outcome::running;
    if (child.done) {
        outcome = !child.launchFailure.empty() ? Outcome::launchFailed : WIFSIGNALED(child.status) ? Outcome::signaled : Outcome::exited;
    }
    Writer result;
    result.number(static_cast<unsigned>(outcome));
    result.number(outcome == Outcome::exited ? WEXITSTATUS(child.status) : outcome == Outcome::signaled ? WTERMSIG(child.status) : 0);
    result.text(child.launchFailure);
    result.text(child.stdoutText);
    result.number(child.stdoutTruncated);
    result.text(child.stderrText);
    result.number(child.stderrTruncated);
    return result.bytes;
}

void supervise(unsigned count, std::string_view originalNamespace, unsigned descriptorCount,
               CleanupClock::time_point initialDeadline = CleanupClock::time_point::max()) {
    struct stat current{};
    systemCheck(::stat("/proc/self/ns/net", &current) == 0, "inspect supervisor namespace");
    std::ifstream mapping("/proc/self/uid_map");
    unsigned long inside{}, outside{}, length{}, extra{};
    mapping >> inside >> outside >> length;
    if (::getuid() != 0 || inside != 0 || length != 1 || (mapping >> extra) || std::to_string(current.st_ino) == originalNamespace ||
        ::getpid() != 1) {
        throw std::runtime_error("supervisor requires a private rootless user/network/PID namespace tree");
    }
    systemCheck(::signal(SIGTERM, interrupt) != SIG_ERR && ::signal(SIGINT, interrupt) != SIG_ERR, "supervisor signals");
    OwnerWatch           owner(count);
    auto                 control = ChannelAccess::attach({3, 4, 5});
    std::vector<Channel> channels;
    for (unsigned i = 0; i != count; ++i) {
        const int base = 6 + static_cast<int>(i) * 3;
        channels.push_back(ChannelAccess::attach({base, base + 1, base + 2}));
    }
    std::vector<Fd> inherited;
    for (unsigned i = 0; i != descriptorCount; ++i) {
        Fd fd(runnerDescriptor(count) + 1 + static_cast<int>(i));
        systemCheck(::fcntl(fd.value, F_SETFD, FD_CLOEXEC) == 0, "protect program descriptor");
        inherited.push_back(std::move(fd));
    }
    Network                                         network(owner);
    std::map<unsigned, Child>                       children;
    std::vector<std::pair<std::uint32_t, unsigned>> waiters;
    // Replies wait here, in order, while the parent has not drained the bounded
    // control queue; a full queue is backpressure, not a session failure.
    std::deque<Message> outbox;
    const auto          flushReplies = [&] {
        while (!outbox.empty() && control.trySend(outbox.front())) {
            outbox.pop_front();
        }
    };
    auto reply = [&](std::uint32_t tag, bool ok, const std::string &value) {
        Writer body;
        body.number(ok);
        body.text(value);
        outbox.push_back({.tag = tag, .payload = std::move(body.bytes)});
        flushReplies();
    };
    // Deliver replies still queued at exit, including the shutdown
    // acknowledgement, within the cleanup deadline.
    const auto drainReplies = [&](CleanupClock::time_point deadline) {
        flushReplies();
        while (!outbox.empty() && CleanupClock::now() < deadline) {
            (void)::poll(nullptr, 0, 2);
            flushReplies();
        }
    };
    bool       cleanupHandled{};
    const auto fallbackDeadline = [&] { return std::min(CleanupClock::now() + 2s, initialDeadline); };
    const auto cleanupChildren  = [&](CleanupClock::time_point deadline) {
        if (cleanupHandled) {
            return;
        }

        std::vector<Child *> remaining;
        remaining.reserve(children.size() + network.keepers.size());
        for (auto &[index, child] : children) {
            remaining.push_back(&child);
        }
        for (auto &keeper : network.keepers) {
            remaining.push_back(&keeper);
        }
        cleanupHandled         = true;
        network.cleanupHandled = true;
        std::exception_ptr failure;
        try {
            stopChildren(remaining, deadline);
        } catch (...) { failure = std::current_exception(); }
        for (auto &[index, child] : children) {
            channels[index].close();
        }
        if (failure) {
            std::rethrow_exception(failure);
        }
    };

    bool stopping = false;
    try {
        while (!stopping && !interrupted) {
            owner.check();
            flushReplies();
            std::vector<pid_t> owned;
            for (auto &[index, child] : children) {
                collect(child);
                if (child.done) {
                    channels[index].close();
                } else {
                    owned.push_back(child.pid);
                }
            }
            for (const auto &keeper : network.keepers) {
                if (!keeper.done) {
                    owned.push_back(keeper.pid);
                }
            }
            reapOrphans(owned);
            for (auto it = waiters.begin(); it != waiters.end();) {
                if (children.at(it->second).done) {
                    reply(it->first, true, processResult(children.at(it->second)));
                    it = waiters.erase(it);
                } else {
                    ++it;
                }
            }
            while (auto message = control.tryReceive()) {
                owner.check();
                try {
                    Reader     reader{message->payload};
                    const auto command = static_cast<Command>(reader.number());
                    if (command == Command::configure) {
                        network.configure(reader);
                    } else if (command == Command::cancel) {
                        const auto tag = reader.number();
                        reader.end();
                        std::erase_if(waiters, [tag](const auto &waiter) { return waiter.first == tag; });
                        continue;
                    } else if (command == Command::launch) {
                        const auto index = reader.number();
                        if (index >= count || children.contains(index)) {
                            throw std::runtime_error("invalid or already launched program");
                        }
                        const auto               node = reader.text();
                        const auto               size = reader.number();
                        std::vector<std::string> arguments;
                        for (unsigned i = 0; i != size; ++i) {
                            arguments.push_back(reader.text());
                        }
                        std::vector<std::pair<std::string, std::string>> environment;
                        const auto                                       variables = reader.number();
                        for (unsigned i = 0; i != variables; ++i) {
                            auto key = reader.text();
                            environment.emplace_back(std::move(key), reader.text());
                        }
                        const auto     cwd = reader.text();
                        ProgramOptions options;
                        auto           source = [&] {
                            const auto slot = reader.number();
                            if (slot >= inherited.size()) {
                                throw std::invalid_argument("invalid program descriptor table index");
                            }
                            return inherited[slot].value;
                        };
                        const auto mapCount = reader.number();
                        if (mapCount > maxInheritedFds) {
                            throw std::invalid_argument("too many inherited descriptors");
                        }
                        for (unsigned i = 0; i != mapCount; ++i) {
                            const int  fd     = source();
                            const auto target = reader.number();
                            if (target > maxChildDescriptor) {
                                throw std::invalid_argument("invalid child descriptor target");
                            }
                            validateTarget(static_cast<int>(target), count);
                            if (std::ranges::any_of(options.mappings,
                                                    [target](const auto &mapping) { return mapping.second == static_cast<int>(target); })) {
                                throw std::invalid_argument("duplicate child descriptor target");
                            }
                            options.mappings.emplace_back(fd, static_cast<int>(target));
                        }
                        for (auto *fd : {&options.output, &options.error}) {
                            const auto present = reader.number();
                            if (present > 1) {
                                throw std::invalid_argument("invalid descriptor presence flag");
                            }
                            if (present) {
                                *fd = source();
                            }
                        }
                        for (auto &limit : options.limits) {
                            const auto present = reader.number();
                            if (present > 1) {
                                throw std::invalid_argument("invalid limit presence flag");
                            }
                            if (present) {
                                limit = reader.wideNumber();
                            }
                        }
                        reader.end();
                        const int                channelBase = 6 + 3 * static_cast<int>(index);
                        const ChannelDescriptors childChannel{channelBase, channelBase + 1, channelBase + 2};
                        children.emplace(index, spawn(owner, network.fd(node), arguments, {}, environment, cwd, childChannel, options));
                    } else if (command == Command::signal) {
                        const auto index  = reader.number();
                        const auto signal = reader.number();
                        reader.end();
                        if (index >= count || !children.contains(index)) {
                            throw std::runtime_error("invalid or unlaunched program");
                        }
                        if (signal >= NSIG) {
                            throw std::invalid_argument("invalid process signal");
                        }

                        auto &child = children.at(index);
                        collect(child);
                        Writer result;
                        result.number(submitSignal(child.pidfd.value, child.done, static_cast<int>(signal)));
                        reply(message->tag, true, result.bytes);
                        continue;
                    } else if (command == Command::wait || command == Command::inspect) {
                        const auto index = reader.number();
                        reader.end();
                        if (!children.contains(index)) {
                            throw std::runtime_error("program has not been launched");
                        }
                        collect(children.at(index));
                        if (children.at(index).done || command == Command::inspect) {
                            reply(message->tag, true, processResult(children.at(index)));
                            continue;
                        }
                        if (waiters.size() == Channel::capacity) {
                            throw std::runtime_error("too many pending process waits");
                        }
                        waiters.emplace_back(message->tag, index);
                        continue;
                    } else if (command == Command::execute) {
                        const auto               node = reader.text();
                        const auto               size = reader.number();
                        std::vector<std::string> arguments;
                        for (unsigned i = 0; i != size; ++i) {
                            arguments.push_back(reader.text());
                        }
                        const auto input = reader.text();
                        reader.end();
                        if (arguments.empty() || (arguments[0] != "ip" && arguments[0] != "nft" && arguments[0] != "tc")) {
                            throw std::runtime_error("execute supports ip, nft and tc only");
                        }
                        reply(message->tag, true, run(owner, network.fd(node), arguments, input));
                        continue;
                    } else if (command == Command::shutdown) {
                        // Both processes share the same monotonic clock. Older
                        // same-tree control fixtures may omit the deadline.
                        auto deadline = fallbackDeadline();
                        if (!reader.bytes.empty()) {
                            deadline = std::min(cleanupDeadline(reader.wideNumber()), initialDeadline);
                        }
                        reader.end();
                        stopping = true;
                        cleanupChildren(deadline);
                    } else {
                        throw std::runtime_error("unknown supervisor command");
                    }
                    reply(message->tag, true, {});
                } catch (const OwnerExited &) { throw; } catch (const std::exception &failure) {
                    reply(message->tag, false, failure.what());
                }
                if (stopping) {
                    break;
                }
            }
            if (stopping) {
                break;
            }
            std::vector<pollfd> fds{{.fd = STDIN_FILENO, .events = POLLHUP, .revents = 0},
                                    {.fd = owner.process.value, .events = POLLIN, .revents = 0},
                                    {.fd = control.notificationFd(), .events = POLLIN, .revents = 0}};
            for (auto &[index, child] : children) {
                if (!child.done) {
                    fds.push_back({.fd = child.pidfd.value, .events = POLLIN, .revents = 0});
                }
                if (child.output.value >= 0) {
                    fds.push_back({.fd = child.output.value, .events = POLLIN, .revents = 0});
                }
                if (child.error.value >= 0) {
                    fds.push_back({.fd = child.error.value, .events = POLLIN, .revents = 0});
                }
            }
            // Orphan exits do not wake the loop, and the parent does not signal freed
            // queue space: a bounded wait reaps orphans and retries pending replies.
            systemCheck(::poll(fds.data(), fds.size(), outbox.empty() ? 250 : 5) >= 0 || errno == EINTR, "poll supervisor");
            owner.check();
        }
    } catch (const OwnerExited &) {
        // There is no caller left to acknowledge. Use the same bounded cleanup
        // as explicit shutdown, including PID-namespace descendant teardown.
        cleanupChildren(fallbackDeadline());
        return;
    } catch (...) {
        cleanupChildren(fallbackDeadline());
        throw;
    }
    cleanupChildren(fallbackDeadline());
    drainReplies(fallbackDeadline());
    // Exiting namespace PID 1 also kills/reaps descendants that outlived their
    // immediate parent, including programs which double-forked.
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc != 4 && argc != 5) {
            throw std::runtime_error(
                "supervisor requires program count, original namespace identity, descriptor count and optional deadline");
        }
        unsigned               count{};
        const std::string_view value(argv[1]);
        const auto             parsed = std::from_chars(value.data(), value.data() + value.size(), count);
        if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() || count > 16) {
            throw std::runtime_error("invalid program count");
        }
        unsigned               descriptors{};
        const std::string_view descriptorText(argv[3]);
        const auto descriptorParsed = std::from_chars(descriptorText.data(), descriptorText.data() + descriptorText.size(), descriptors);
        if (descriptorParsed.ec != std::errc{} || descriptorParsed.ptr != descriptorText.data() + descriptorText.size() ||
            descriptors > count * (maxInheritedFds + 2)) {
            throw std::runtime_error("invalid program descriptor count");
        }
        auto deadline = CleanupClock::time_point::max();
        if (argc == 5) {
            std::uint64_t          encoded{};
            const std::string_view deadlineText(argv[4]);
            const auto deadlineParsed = std::from_chars(deadlineText.data(), deadlineText.data() + deadlineText.size(), encoded);
            if (deadlineParsed.ec != std::errc{} || deadlineParsed.ptr != deadlineText.data() + deadlineText.size()) {
                throw std::invalid_argument("invalid session cleanup deadline");
            }
            deadline = cleanupDeadline(encoded);
        }
        supervise(count, argv[2], descriptors, deadline);
        return 0;
    } catch (const std::exception &failure) {
        std::cerr << "gentest harness supervisor: " << failure.what() << '\n';
        return 1;
    }
}
