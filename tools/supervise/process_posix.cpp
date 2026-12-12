#include "process.h"

#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <optional>
#include <spawn.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif
#include <stdexcept>
#include <sys/stat.h>
#include <sys/wait.h>
#include <system_error>
#include <thread>
#include <unistd.h>
#include <utility>

extern char **environ;

namespace gentest::supervisor {
namespace {

void check(int error, const char *operation) {
    if (error != 0)
        throw std::system_error(error, std::generic_category(), operation);
}

// A signal handler only records interruption. The wait loop cleans up the group
// before the supervisor reports cancellation.
volatile std::sig_atomic_t interrupted = 0;

extern "C" void interruptSupervisor(int signal) { interrupted = signal; }

class SignalDisposition {
  public:
    SignalDisposition(int signal, void (*handler)(int)) : signal_(signal) {
        struct sigaction action{};
        action.sa_handler = handler;
        sigemptyset(&action.sa_mask);
        if (::sigaction(signal_, &action, &previous_) == -1)
            check(errno, "set supervisor signal disposition");

        // A launcher can start us with this signal blocked. Deliver it while
        // we own the child, after its handler is in place.
        sigset_t signals;
        sigemptyset(&signals);
        sigaddset(&signals, signal_);
        if (::sigprocmask(SIG_UNBLOCK, &signals, &previousMask_) == -1) {
            const int error = errno;
            ::sigaction(signal_, &previous_, nullptr);
            check(error, "unblock supervisor signal");
        }
    }
    ~SignalDisposition() {
        ::sigprocmask(SIG_SETMASK, &previousMask_, nullptr);
        ::sigaction(signal_, &previous_, nullptr);
    }
    SignalDisposition(const SignalDisposition &)            = delete;
    SignalDisposition &operator=(const SignalDisposition &) = delete;

  private:
    int              signal_;
    struct sigaction previous_{};
    sigset_t         previousMask_{};
};

struct SpawnActions {
    posix_spawn_file_actions_t value{};
    SpawnActions() { check(::posix_spawn_file_actions_init(&value), "initialize child descriptors"); }
    ~SpawnActions() { ::posix_spawn_file_actions_destroy(&value); }
    SpawnActions(const SpawnActions &)            = delete;
    SpawnActions &operator=(const SpawnActions &) = delete;
};

struct SpawnAttributes {
    posix_spawnattr_t value{};
    SpawnAttributes() { check(::posix_spawnattr_init(&value), "initialize child process attributes"); }
    ~SpawnAttributes() { ::posix_spawnattr_destroy(&value); }
    SpawnAttributes(const SpawnAttributes &)            = delete;
    SpawnAttributes &operator=(const SpawnAttributes &) = delete;
};

// This group leader holds the read end of the supervisor's liveness pipe. If
// an outer test runner kills the supervisor, EOF still reaches the guardian.
[[noreturn]] void watchSupervisor(const std::array<int, 2> &pipe, long limit) noexcept {
    // A guardian must not keep another owner's liveness pipe open. Only
    // async-signal-safe operations are permitted between fork and _exit.
    if (pipe[0] != 0 && ::dup2(pipe[0], 0) == -1)
        ::_exit(1);
#if defined(__linux__) && defined(SYS_close_range)
    if (::syscall(SYS_close_range, 1U, ~0U, 0) != 0)
#endif
    {
        for (long fd = 1; fd < limit; ++fd)
            ::close(static_cast<int>(fd));
    }
    char byte{};
    while (::read(0, &byte, 1) == -1 && errno == EINTR) {}

    // If the supervisor died before creating this group, there are no children
    // to kill and the guardian still belongs to the launcher's group.
    ::kill(-::getpid(), SIGKILL);
    ::_exit(1);
}

auto killAndReap(pid_t child) noexcept -> int {
    if (child <= 0)
        return 0;

    // A competing reaper violates the ownership contract. Never signal
    // a saved child identifier if it is no longer ours.
    pid_t observed;
    do {
        observed = ::waitpid(child, nullptr, WNOHANG);
    } while (observed == -1 && errno == EINTR);
    if (observed != 0)
        return observed == child ? 0 : errno;

    int error = 0;
    if (::kill(child, SIGKILL) == -1 && errno != ESRCH)
        error = errno;
    // A process in uninterruptible kernel work may outlive SIGKILL.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    for (;;) {
        const auto reaped = ::waitpid(child, nullptr, WNOHANG);
        if (reaped == child)
            return error;
        if (reaped == -1 && errno != EINTR)
            return errno;
        if (std::chrono::steady_clock::now() >= deadline)
            return ETIMEDOUT;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

class ChildGroup {
  public:
    explicit ChildGroup(Owner *owner) : owner_(owner) {
        const auto limit = ::sysconf(_SC_OPEN_MAX);
        if (limit < 0)
            throw std::runtime_error("cannot determine descriptor limit");
        std::array<int, 2> pipe{};
#if defined(__linux__)
        if (::pipe2(pipe.data(), O_CLOEXEC) == -1)
#else
        if (::pipe(pipe.data()) == -1)
#endif
            check(errno, "create supervisor liveness pipe");
        // Keep the liveness writer out of inherited standard stream slots.
        if (pipe[1] <= STDERR_FILENO) {
            const int writer = ::fcntl(pipe[1], F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
            const int error  = errno;
            ::close(pipe[1]);
            if (writer == -1) {
                ::close(pipe[0]);
                check(error, "relocate liveness writer");
            }
            pipe[1] = writer;
        }
        if (::fcntl(pipe[1], F_SETFD, FD_CLOEXEC) == -1) {
            const int error = errno;
            ::close(pipe[0]);
            ::close(pipe[1]);
            check(error, "protect supervisor liveness pipe");
        }

        guardian_ = ::fork();
        if (guardian_ == 0)
            watchSupervisor(pipe, limit);
        const int forkError = errno;
        ::close(pipe[0]);
        liveness_ = pipe[1];
        if (guardian_ == -1) {
            ::close(liveness_);
            check(forkError, "fork supervised process group guardian");
        }

        // Only the parent creates the group. Concurrent setpgid calls for the
        // same guardian can fail on Darwin. Spawn joins the established group.
        if (::setpgid(guardian_, guardian_) == -1) {
            const int error = errno;
            stop();
            check(error, "establish supervised process group");
        }
    }
    ~ChildGroup() { stop(); }
    ChildGroup(const ChildGroup &)            = delete;
    ChildGroup &operator=(const ChildGroup &) = delete;

    auto id() const -> pid_t { return guardian_; }
    void adopt(pid_t child) { child_ = child; }

    // The guardian and child stay waitable until the group has been signalled,
    // so its identifier cannot refer to an unrelated group during cleanup.
    auto stop() noexcept -> int {
        const pid_t guardian = std::exchange(guardian_, -1);
        if (guardian < 0)
            return 0;
        int error = 0;
        if (::kill(-guardian, SIGKILL) == -1 && errno != ESRCH)
            error = errno;
        ::close(liveness_);

        const int childError = killAndReap(child_);
        const int guardError = killAndReap(guardian);
        if (owner_) {
            for (int code : {error, childError, guardError})
                if (code != 0)
                    owner_->cleanupErrors.emplace_back(code, std::generic_category());
            return 0;
        }
        return error != 0 ? error : (childError != 0 ? childError : guardError);
    }

  private:
    Owner *owner_;
    pid_t  guardian_ = -1;
    pid_t  child_    = -1;
    int    liveness_ = -1;
};

} // namespace

auto runChild(const std::vector<std::string> &command, const std::filesystem::path &output, const std::function<bool()> &expired,
              std::chrono::milliseconds pollInterval, Owner *owner) -> ChildResult {
    if (command.empty() || command.front().empty())
        throw std::invalid_argument("empty supervised command");

    // The standalone supervisor waits for one child at a time. SIGCHLD must
    // retain a waitable child even if the invoking shell ignored the signal.
    std::array<std::optional<SignalDisposition>, 5> signals;
    if (!owner) {
        interrupted = 0;
        signals[0].emplace(SIGHUP, interruptSupervisor);
        signals[1].emplace(SIGINT, interruptSupervisor);
        signals[2].emplace(SIGQUIT, interruptSupervisor);
        signals[3].emplace(SIGTERM, interruptSupervisor);
        signals[4].emplace(SIGCHLD, SIG_DFL);
    } else {
        struct sigaction action{};
        if (::sigaction(SIGCHLD, nullptr, &action) == -1)
            check(errno, "inspect child signal disposition");
        if (action.sa_handler == SIG_IGN || (static_cast<unsigned>(action.sa_flags) & static_cast<unsigned>(SA_NOCLDWAIT)) != 0)
            throw std::runtime_error("process ownership requires waitable children");
    }

    SpawnActions actions;
    if (!output.empty()) {
        check(::posix_spawn_file_actions_addopen(&actions.value, STDOUT_FILENO, output.c_str(), O_CREAT | O_EXCL | O_WRONLY,
                                                 S_IRUSR | S_IWUSR),
              "redirect child stdout");
        check(::posix_spawn_file_actions_adddup2(&actions.value, STDOUT_FILENO, STDERR_FILENO), "redirect child stderr");
    }

    ChildGroup      group(owner);
    SpawnAttributes attributes;
    sigset_t        childMask;
    sigemptyset(&childMask);
    check(::posix_spawnattr_setsigmask(&attributes.value, &childMask), "unblock child signals");
    check(::posix_spawnattr_setpgroup(&attributes.value, group.id()), "set child process group");
    short flags = POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK;
#ifdef POSIX_SPAWN_CLOEXEC_DEFAULT
    if (owner) {
        flags |= POSIX_SPAWN_CLOEXEC_DEFAULT;
        for (int fd = 0; fd <= 2; ++fd)
            if (::fcntl(fd, F_GETFD) != -1)
                check(::posix_spawn_file_actions_addinherit_np(&actions.value, fd), "inherit standard descriptor");
    }
#endif
    check(::posix_spawnattr_setflags(&attributes.value, flags), "configure child process group");

    // posix_spawnp's C interface accepts mutable pointers, but the call leaves
    // the argument strings unchanged.
    std::vector<char *> arguments;
    arguments.reserve(command.size() + 1);
    for (const auto &arg : command)
        arguments.push_back(const_cast<char *>(arg.c_str()));
    arguments.push_back(nullptr);

    pid_t child{};
    check(::posix_spawnp(&child, arguments.front(), &actions.value, &attributes.value, arguments.data(), environ),
          "launch supervised command");
    group.adopt(child);
    if (owner)
        owner->launched();

    for (;;) {
        if (!owner && interrupted != 0)
            throw std::runtime_error("supervisor interrupted by signal " + std::to_string(interrupted));

        siginfo_t info{};
        if (::waitid(P_PID, static_cast<id_t>(child), &info, WEXITED | WNOHANG | WNOWAIT) == -1) {
            if (errno == EINTR)
                continue;
            check(errno, "wait for supervised command");
        }
        if (info.si_pid == child) {
            check(group.stop(), "clean up supervised process group");
            return {.exit   = info.si_code == CLD_EXITED ? ChildExit::exited : ChildExit::signaled,
                    .status = static_cast<unsigned long>(info.si_status)};
        }

        if (expired()) {
            check(group.stop(), "terminate timed-out process group");
            return {.exit = ChildExit::timedOut, .status = 0};
        }
        std::this_thread::sleep_for(pollInterval);
    }
}

} // namespace gentest::supervisor
