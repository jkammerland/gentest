#include "system.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <climits>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fmt/format.h>
#include <iterator>
#include <poll.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <system_error>
#include <unistd.h>
#include <utility>
#if defined(__linux__)
#include <sys/prctl.h>
#endif
#if defined(__APPLE__)
#include <crt_externs.h>
#include <libproc.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#else
#include <filesystem>
#include <fstream>
#include <sstream>
#endif

extern char **environ;
#if defined(GENTEST_COVERAGE)
extern "C" void __gcov_dump();
#endif

namespace gentest::detail::team {
namespace {

// Where a restarted program finds its channel.
constexpr int channel_descriptor = 3;

[[noreturn]] void raise(int error, const char *operation) { throw std::system_error(error, std::generic_category(), operation); }

void check(int error, const char *operation) {
    if (error != 0)
        raise(error, operation);
}

// For poll(): whole milliseconds, never early, and -1 for no limit.
auto pollTime(Clock::time_point deadline) -> int {
    if (deadline == Clock::time_point::max())
        return -1;
    const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
    return static_cast<int>(std::clamp<std::chrono::milliseconds::rep>(left, 0, INT_MAX));
}

struct Descriptor {
    int value = -1;
    explicit Descriptor(int descriptor) : value(descriptor) {}
    ~Descriptor() { close(); }
    Descriptor(const Descriptor &)            = delete;
    Descriptor &operator=(const Descriptor &) = delete;
    void        close() {
        if (value >= 0)
            ::close(std::exchange(value, -1));
    }
};

// Keep a descriptor away from the standard streams and from the one that a restarted program expects, so that
// installing it there never overwrites or skips it.
void moveUp(int &descriptor) {
    const int moved = ::fcntl(descriptor, F_DUPFD_CLOEXEC, 10);
    if (moved < 0)
        raise(errno, "move a team's channel");
    ::close(std::exchange(descriptor, moved));
}

auto makeChannel() -> std::array<int, 2> {
    std::array<int, 2> ends{-1, -1};
#if defined(SOCK_CLOEXEC)
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends.data()) != 0)
#else
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, ends.data()) != 0)
#endif
        raise(errno, "create a team's channel");
    try {
        for (int &end : ends) {
            moveUp(end);
            // macOS ignores MSG_DONTWAIT when it sends.
            if (::fcntl(end, F_SETFL, O_NONBLOCK) != 0)
                raise(errno, "configure a team's channel");
#if defined(SO_NOSIGPIPE)
            const int on = 1;
            if (::setsockopt(end, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on)) != 0)
                raise(errno, "configure a team's channel");
#endif
        }
    } catch (...) {
        ::close(ends[0]);
        ::close(ends[1]);
        throw;
    }
    return ends;
}

auto sendFlags() -> int {
#if defined(MSG_NOSIGNAL)
    return MSG_NOSIGNAL | MSG_DONTWAIT;
#else
    return MSG_DONTWAIT;
#endif
}

// The arguments that this program was started with, for a main() that reads them before it runs the tests.
auto originalArguments() -> std::vector<std::string> {
    std::vector<std::string> arguments;
#if defined(__APPLE__)
    char **argv = *_NSGetArgv();
    for (int i = 0; i < *_NSGetArgc(); ++i)
        arguments.emplace_back(argv[i]);
#else
    std::ifstream file("/proc/self/cmdline", std::ios::binary);
    std::string   text(std::istreambuf_iterator<char>(file), {});
    for (std::size_t at = 0; at < text.size();) {
        const auto end = std::min(text.find('\0', at), text.size());
        arguments.push_back(text.substr(at, end - at));
        at = end + 1;
    }
#endif
    if (arguments.empty())
        arguments.emplace_back("gentest");
    return arguments;
}

// NOLINTNEXTLINE(modernize-use-string-view): only some systems return a constant.
auto programPath() -> std::string {
#if defined(__linux__)
    // The running image itself, even after a rebuild replaced its file.
    return "/proc/self/exe";
#elif defined(__APPLE__)
    std::array<char, PROC_PIDPATHINFO_MAXSIZE> path{};
    if (::proc_pidpath(::getpid(), path.data(), static_cast<std::uint32_t>(path.size())) <= 0)
        raise(errno, "find the running program");
    return path.data();
#else
    raise(ENOTSUP, "gentest::Team on this system");
#endif
}

struct SpawnActions {
    posix_spawn_file_actions_t value{};
    SpawnActions() { check(::posix_spawn_file_actions_init(&value), "prepare a team's process"); }
    ~SpawnActions() { ::posix_spawn_file_actions_destroy(&value); }
    SpawnActions(const SpawnActions &)            = delete;
    SpawnActions &operator=(const SpawnActions &) = delete;
};

struct SpawnAttributes {
    posix_spawnattr_t value{};
    SpawnAttributes() { check(::posix_spawnattr_init(&value), "prepare a team's process"); }
    ~SpawnAttributes() { ::posix_spawnattr_destroy(&value); }
    SpawnAttributes(const SpawnAttributes &)            = delete;
    SpawnAttributes &operator=(const SpawnAttributes &) = delete;
};

struct Started {
    pid_t  process = -1;
    Stream stream;
};

// Start this program again. A leader gets a session, and with it a process group, which everything that it starts joins.
// Without a terminal, no process of a team can be stopped for using one in the background.
auto start(std::string_view mode, bool leader) -> Started {
    const auto ends = makeChannel();
    Stream     ours(ends[0]);
    Descriptor theirs(ends[1]);

    SpawnActions actions;
    check(::posix_spawn_file_actions_addopen(&actions.value, STDIN_FILENO, "/dev/null", O_RDONLY, 0), "prepare a team's process");
    check(::posix_spawn_file_actions_adddup2(&actions.value, theirs.value, channel_descriptor), "prepare a team's process");

    // Start with ordinary signal handling, whatever this thread blocks.
    SpawnAttributes attributes;
    sigset_t        none;
    sigset_t        defaults;
    sigemptyset(&none);
    sigemptyset(&defaults);
    sigaddset(&defaults, SIGCHLD);
    check(::posix_spawnattr_setsigmask(&attributes.value, &none), "prepare a team's process");
    check(::posix_spawnattr_setsigdefault(&attributes.value, &defaults), "prepare a team's process");
    auto flags = static_cast<unsigned>(POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    if (leader)
        flags |= static_cast<unsigned>(POSIX_SPAWN_SETSID);
#if defined(POSIX_SPAWN_CLOEXEC_DEFAULT)
    // Without an atomic close-on-exec flag, another thread's descriptors could slip through.
    flags |= static_cast<unsigned>(POSIX_SPAWN_CLOEXEC_DEFAULT);
    for (const int stream : {STDOUT_FILENO, STDERR_FILENO})
        if (::fcntl(stream, F_GETFD) != -1)
            check(::posix_spawn_file_actions_addinherit_np(&actions.value, stream), "prepare a team's process");
#endif
    check(::posix_spawnattr_setflags(&attributes.value, static_cast<short>(flags)), "prepare a team's process");

    const auto token = newToken();
    auto       entry = fmt::format("{}={}:{}", mode_variable, mode, token);

    const std::string   prefix = std::string(mode_variable) + "=";
    std::vector<char *> environment;
    for (char **variable = environ; variable && *variable; ++variable)
        if (!std::string_view(*variable).starts_with(prefix))
            environment.push_back(*variable);
    environment.push_back(entry.data());
    environment.push_back(nullptr);

    auto                texts = originalArguments();
    std::vector<char *> arguments;
    arguments.reserve(texts.size() + 1);
    for (auto &text : texts)
        arguments.push_back(text.data());
    arguments.push_back(nullptr);

    Started    started;
    const auto path = programPath();
    check(::posix_spawn(&started.process, path.c_str(), &actions.value, &attributes.value, arguments.data(), environment.data()),
          "start this program again");
    started.stream = std::move(ours);
    // The channel holds it until the program is ready to read.
    (void)started.stream.write(frame(Message{.op = Op::greeting, .text = token}), Clock::time_point::max());
    return started;
}

// Collect a process that ended. Empty while it runs.
auto collect(pid_t process) -> std::optional<ProcessEnd> {
    int   status = 0;
    pid_t got    = 0;
    do {
        got = ::waitpid(process, &status, WNOHANG);
    } while (got < 0 && errno == EINTR);
    if (got == 0)
        return {};
    if (got < 0)
        return ProcessEnd{};
    if (WIFSIGNALED(status))
        return ProcessEnd{.kind = ProcessEnd::Kind::killed, .code = static_cast<std::uint32_t>(WTERMSIG(status))};
    return ProcessEnd{.kind = ProcessEnd::Kind::exited, .code = static_cast<std::uint32_t>(WEXITSTATUS(status))};
}

} // namespace

auto ProcessEnd::plannedCrash() const -> bool { return kind == Kind::killed && code == SIGKILL; }
auto ProcessEnd::stopped() const -> bool { return kind == Kind::killed && code == SIGKILL; }

auto ProcessEnd::describe() const -> std::string {
    switch (kind) {
    case Kind::exited: return fmt::format("exited with status {}", code);
    case Kind::killed: return fmt::format("was killed by signal {} ({})", code, ::strsignal(static_cast<int>(code)));
    case Kind::unknown: break;
    }
    return "ended, but the system didn't say how";
}

void Stream::close() {
    if (native_ != none)
        ::close(static_cast<int>(release()));
}

auto Stream::write(std::span<const std::byte> bytes, Clock::time_point deadline) const -> bool {
    const int descriptor = static_cast<int>(native_);
    while (!bytes.empty()) {
        const auto count = ::send(descriptor, bytes.data(), bytes.size(), sendFlags());
        if (count >= 0) {
            bytes = bytes.subspan(static_cast<std::size_t>(count));
            continue;
        }
        if (errno == EINTR)
            continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK && errno != ENOBUFS)
            return false;

        pollfd entry{.fd = descriptor, .events = POLLOUT, .revents = 0};
        if (::poll(&entry, 1, pollTime(deadline)) == 0)
            return false;
    }
    return true;
}

auto Stream::read(FrameBuffer &into, Clock::time_point deadline) const -> Read {
    std::array<std::byte, 65536> bytes;
    const int                    descriptor = static_cast<int>(native_);
    bool                         late       = false;
    for (;;) {
        const auto count = ::recv(descriptor, bytes.data(), bytes.size(), MSG_DONTWAIT);
        if (count > 0) {
            into.append(std::span(bytes).first(static_cast<std::size_t>(count)));
            return Read::data;
        }
        if (count == 0)
            return Read::closed;
        if (errno == EINTR)
            continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK)
            return Read::closed;
        if (late)
            return Read::timeout;

        pollfd entry{.fd = descriptor, .events = POLLIN, .revents = 0};
        // If this process was stopped meanwhile, macOS says that the time is up without looking again.
        late = ::poll(&entry, 1, pollTime(deadline)) == 0;
    }
}

// NOLINTNEXTLINE(modernize-use-string-view): only some systems return a constant.
auto programIdentity() -> std::string {
#if defined(__APPLE__)
    // The linker gives every build of a program an identifier of its own.
    for (std::uint32_t i = 0; i < ::_dyld_image_count(); ++i) {
        const auto *header = reinterpret_cast<const mach_header_64 *>(::_dyld_get_image_header(i));
        if (!header || header->magic != MH_MAGIC_64 || header->filetype != MH_EXECUTE)
            continue;
        const auto *command = reinterpret_cast<const std::byte *>(header + 1);
        for (std::uint32_t n = 0; n < header->ncmds; ++n) {
            const auto *load = reinterpret_cast<const load_command *>(command);
            if (load->cmd == LC_UUID) {
                std::string text;
                for (const auto byte : reinterpret_cast<const uuid_command *>(command)->uuid)
                    text += fmt::format("{:02x}", byte);
                return text;
            }
            command += load->cmdsize;
        }
    }
    return "no identifier";
#else
    // Linux starts the running image itself.
    return "this image";
#endif
}

auto readPrivateMode() -> std::optional<PrivateMode> {
    const char *value = std::getenv(mode_variable);
    if (!value)
        return {};
    const std::string_view text  = value;
    const auto             colon = text.find(':');
    PrivateMode found{.mode = std::string(text.substr(0, colon)), .token = colon == text.npos ? "" : std::string(text.substr(colon + 1))};
    // Nothing that this process starts may take part.
    ::unsetenv(mode_variable);

    if (found.mode != "supervisor" && found.mode != "member") {
        (void)std::fprintf(stderr, "gentest: %s is private to gentest::Team. Remove it from the environment\n", mode_variable);
        std::_Exit(1);
    }
    int       type   = 0;
    socklen_t length = sizeof(type);
    if (::getsockopt(channel_descriptor, SOL_SOCKET, SO_TYPE, &type, &length) != 0 || type != SOCK_STREAM) {
        (void)std::fprintf(stderr,
                           "gentest: descriptor %d is not what a gentest::Team opened. main() must not close descriptors that it didn't "
                           "open. If no team started this program, remove %s from the environment\n",
                           channel_descriptor, mode_variable);
        std::_Exit(1);
    }
    (void)::fcntl(channel_descriptor, F_SETFD, FD_CLOEXEC);
    found.stream = Stream(channel_descriptor);
#if defined(__linux__)
    // If something kills the supervisor, nobody else is sure to find this process.
    if (found.mode == "member")
        (void)::prctl(PR_SET_PDEATHSIG, SIGKILL);
#endif
    return found;
}

auto processId() -> std::int64_t { return ::getpid(); }

void saveCoverage() {
#if defined(GENTEST_COVERAGE)
    __gcov_dump();
#endif
}

void endNow(int status) {
    flushOutput();
    (void)std::fflush(nullptr);
    saveCoverage();
    std::_Exit(status);
}

void endAsCrash() {
    saveCoverage();
    for (;;)
        ::kill(::getpid(), SIGKILL);
}

namespace {

enum class Child : std::uint8_t { running, ended, lost };

// Look without collecting it: its process identifier must keep naming its group until that has been signalled.
auto look(pid_t process) -> Child {
    siginfo_t info{};
    if (::waitid(P_PID, static_cast<id_t>(process), &info, WEXITED | WNOHANG | WNOWAIT) != 0)
        return errno == ECHILD ? Child::lost : Child::running;
    // macOS reports a stopped process here too.
    const bool ended = info.si_pid == process && (info.si_code == CLD_EXITED || info.si_code == CLD_KILLED || info.si_code == CLD_DUMPED);
    return ended ? Child::ended : Child::running;
}

} // namespace

struct SupervisorProcess::Impl {
    pid_t                     process   = -1;
    bool                      collected = false;
    std::optional<ProcessEnd> end;
};

SupervisorProcess::SupervisorProcess(std::string_view mode) : impl_(std::make_unique<Impl>()) {
    auto started   = start(mode, true);
    impl_->process = started.process;
    stream_        = std::move(started.stream);
}
SupervisorProcess::~SupervisorProcess() { (void)stop(false); }

auto SupervisorProcess::ended() -> bool { return impl_->collected || look(impl_->process) != Child::running; }
auto SupervisorProcess::end() const -> const std::optional<ProcessEnd> & { return impl_->end; }

auto SupervisorProcess::stop(bool finished) -> bool {
    if (impl_->collected)
        return true;
    // It sent its result before its own end.
    const auto patience = Clock::now() + cleanup_time;
    while (finished && look(impl_->process) == Child::running && Clock::now() < patience)
        (void)::poll(nullptr, 0, 1);

    const auto state = look(impl_->process);
    if (state == Child::lost) {
        // The test ignores or handles SIGCHLD, so the system may have given the identifier to another process.
        // The group can't be signalled any more.
        impl_->collected = true;
        return finished;
    }

    ::kill(-impl_->process, SIGKILL);
    const auto limit = Clock::now() + cleanup_time;
    for (;;) {
        if (const auto end = collect(impl_->process)) {
            impl_->collected = true;
            if (state == Child::ended)
                impl_->end = end;
            return true;
        }
        if (Clock::now() >= limit)
            return false;
        (void)::poll(nullptr, 0, 1);
    }
}

namespace {

// Wakes the supervisor when one of its processes ends.
int  child_writer = -1;
void onChild(int) {
    const int  saved = errno;
    const char byte  = 0;
    (void)!::write(child_writer, &byte, 1);
    errno = saved;
}

} // namespace

struct Hub::Impl {
    struct Peer {
        Stream stream;
        Outbox outgoing;
        pid_t  process   = -1;
        bool   running   = false;
        bool   cut_short = false; // It was still saving its core dump when it was killed.
    };

    std::vector<Peer>  peers;
    std::array<int, 2> child{-1, -1};

    // Read what is there now. A process that writes without pause can't hold up the others.
    void read(std::size_t index, std::vector<Event> &events, bool everything) {
        auto &peer = peers[index];
        Bytes all;
        bool  closed = false;
        for (;;) {
            std::array<std::byte, 65536> bytes;
            const auto                   count = ::recv(static_cast<int>(peer.stream.native()), bytes.data(), bytes.size(), MSG_DONTWAIT);
            if (count > 0) {
                all.insert(all.end(), bytes.begin(), bytes.begin() + count);
                if (!everything || all.size() > max_frame)
                    break;
                continue;
            }
            if (count < 0 && errno == EINTR)
                continue;
            closed = count == 0 || (errno != EAGAIN && errno != EWOULDBLOCK);
            break;
        }
        if (!all.empty())
            events.push_back({.peer = index, .kind = Event::Kind::bytes, .bytes = std::move(all)});
        if (closed) {
            peer.stream.close();
            events.push_back({.peer = index, .kind = Event::Kind::closed});
        }
    }

    // Write what fits now, up to a limit: a reader that keeps up can't hold up the others or the deadline.
    void write(Peer &peer) {
        std::size_t left = std::size_t{1} << 20U;
        while (left != 0 && !peer.outgoing.empty() && peer.stream.native() != Stream::none) {
            const auto bytes = peer.outgoing.front(left);
            const auto count = ::send(static_cast<int>(peer.stream.native()), bytes.data(), bytes.size(), sendFlags());
            if (count >= 0) {
                peer.outgoing.remove(static_cast<std::size_t>(count));
                left -= static_cast<std::size_t>(count);
                continue;
            }
            if (errno == EINTR)
                continue;
            if (errno != EAGAIN && errno != EWOULDBLOCK && errno != ENOBUFS)
                peer.outgoing.clear(); // The other end is gone. Its own events tell how.
            return;
        }
        if (peer.stream.native() == Stream::none)
            peer.outgoing.clear();
    }

    void collectEnded(std::vector<Event> &events) {
        for (std::size_t i = 0; i < peers.size(); ++i) {
            auto &peer = peers[i];
            if (!peer.running)
                continue;
            auto end = collect(peer.process);
            if (!end)
                continue;
            end->cut_short = peer.cut_short && end->stopped();
            peer.running   = false;
            // All that it sent is here. A program that it started may still hold the channel, so don't wait for its end.
            if (peer.stream.native() != Stream::none)
                read(i, events, true);
            peer.stream.close();
            events.push_back({.peer = i, .kind = Event::Kind::ended, .end = *end});
        }
    }
};

Hub::Hub() : impl_(std::make_unique<Impl>()) {
    if (::pipe(impl_->child.data()) != 0)
        raise(errno, "watch a team's processes");
    for (int &end : impl_->child) {
        moveUp(end);
        (void)::fcntl(end, F_SETFL, O_NONBLOCK);
    }
    child_writer = impl_->child[1];
    struct sigaction action{};
    action.sa_handler = &onChild;
    action.sa_flags   = SA_RESTART | SA_NOCLDSTOP;
    sigemptyset(&action.sa_mask);
    if (::sigaction(SIGCHLD, &action, nullptr) != 0)
        raise(errno, "watch a team's processes");

    // main() ran in this process too, and may have blocked it.
    sigset_t child;
    sigemptyset(&child);
    sigaddset(&child, SIGCHLD);
    check(::pthread_sigmask(SIG_UNBLOCK, &child, nullptr), "watch a team's processes");
}
// Only end() leaves the supervisor, so the signal handler's pipe is never closed.
Hub::~Hub() = default;

auto Hub::adopt(Stream stream) -> std::size_t {
    impl_->peers.push_back({.stream = std::move(stream), .outgoing = {}});
    return impl_->peers.size() - 1;
}

auto Hub::launch(std::string_view mode) -> std::size_t {
    auto started = start(mode, false);
    impl_->peers.push_back({.stream = std::move(started.stream), .outgoing = {}, .process = started.process, .running = true});
    return impl_->peers.size() - 1;
}

void Hub::send(std::size_t peer, Bytes bytes) {
    auto &target = impl_->peers[peer];
    target.outgoing.add(bytes);
    impl_->write(target);
}

auto Hub::sent(std::size_t peer) const -> bool { return impl_->peers[peer].outgoing.empty(); }

auto Hub::wait(Clock::time_point deadline) -> std::vector<Event> {
    std::vector<Event> events;
    for (;;) {
        std::vector<pollfd> entries;
        entries.push_back({.fd = impl_->child[0], .events = POLLIN, .revents = 0});
        for (const auto &peer : impl_->peers) {
            const auto wanted = static_cast<short>(peer.outgoing.empty() ? POLLIN : POLLIN | POLLOUT);
            entries.push_back({.fd = static_cast<int>(peer.stream.native()), .events = wanted, .revents = 0});
        }
        // Look at the processes once a second even without a signal, in case something in this program took the handler away.
        const auto slice = std::min(deadline, Clock::now() + std::chrono::seconds(1));
        const int  ready = ::poll(entries.data(), static_cast<nfds_t>(entries.size()), pollTime(slice));

        std::array<char, 256> signals{};
        while (::read(impl_->child[0], signals.data(), signals.size()) > 0) {}
        if (ready > 0) {
            for (std::size_t i = 0; i < impl_->peers.size(); ++i) {
                const auto happened = static_cast<unsigned>(entries[i + 1].revents);
                if ((happened & static_cast<unsigned>(POLLOUT)) != 0)
                    impl_->write(impl_->peers[i]);
                if ((happened & static_cast<unsigned>(POLLIN | POLLHUP | POLLERR | POLLNVAL)) != 0)
                    impl_->read(i, events, false);
            }
        }
        impl_->collectEnded(events);
        // Also return after a write, since the caller may only be waiting for its last bytes to leave.
        if (!events.empty() || ready > 0 || Clock::now() >= deadline)
            return events;
    }
}

namespace {

auto savesCore([[maybe_unused]] pid_t process) -> bool {
#if defined(__linux__)
    std::ifstream status(fmt::format("/proc/{}/status", process));
    for (std::string line; std::getline(status, line);)
        if (line.starts_with("CoreDumping:"))
            return line.ends_with('1');
#endif
    return false;
}

auto exits(pid_t process) -> bool {
#if defined(__linux__)
    // The flags are the 7th field after the program's name, which can hold spaces and parentheses.
    std::ifstream      file(fmt::format("/proc/{}/stat", process));
    std::string        text(std::istreambuf_iterator<char>(file), {});
    std::istringstream fields(text.substr(std::min(text.rfind(')') + 1, text.size())));
    std::string        skipped;
    unsigned long      flags = 0;
    for (int i = 0; i < 6; ++i)
        fields >> skipped;
    constexpr unsigned long exiting = 0x4; // PF_EXITING in the kernel's sched.h.
    return fields >> flags && (flags & exiting) != 0;
#elif defined(__APPLE__)
    proc_bsdinfo info{};
    return ::proc_pidinfo(process, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) == sizeof(info) && (info.pbi_flags & PROC_FLAG_INEXIT) != 0;
#else
    (void)process;
    return false;
#endif
}

// Whether a process has halted or ended. One that is crashing does neither until the system has dealt with that.
auto settled(pid_t process) -> bool {
    siginfo_t info{};
    return ::waitid(P_PID, static_cast<id_t>(process), &info, WEXITED | WSTOPPED | WNOHANG | WNOWAIT) != 0 || info.si_pid == process;
}

// Whether a halted process has crashed: with more than one thread, it can halt before the system delivers the signal.
auto crashIsPending([[maybe_unused]] pid_t process) -> bool {
#if defined(__linux__)
    unsigned long long crashes = 0;
    for (const int signal : {SIGILL, SIGTRAP, SIGABRT, SIGBUS, SIGFPE, SIGSEGV, SIGSYS})
        crashes |= 1ULL << static_cast<unsigned>(signal - 1);

    std::error_code                     error;
    std::filesystem::directory_iterator thread(fmt::format("/proc/{}/task", process), error);
    for (; !error && thread != std::filesystem::directory_iterator{}; thread.increment(error)) {
        std::ifstream      status(thread->path() / "status");
        std::string        field;
        unsigned long long pending = 0;
        while (status >> field)
            if (field == "SigPnd:" && status >> std::hex >> pending)
                break;
        if ((pending & crashes) != 0)
            return true;
    }
#endif
    return false;
}

} // namespace

auto Hub::isEnding(std::size_t peer) const -> bool {
    const auto process = impl_->peers[peer].process;
    return savesCore(process) || exits(process);
}

void Hub::stopProcesses() {
    // Halt all before the first one ends and closes what others are connected to.
    // Each is an uncollected child, so its identifier can't name anything else.
    for (const auto &peer : impl_->peers)
        if (peer.running)
            ::kill(peer.process, SIGSTOP);

    // SIGKILL would replace the signal that a process is already dying of. All others have halted, so let it end.
    const auto start = Clock::now();
    for (bool wait = true; std::exchange(wait, false);) {
        for (auto &peer : impl_->peers) {
            if (!peer.running)
                continue;
            if (settled(peer.process)) {
                if (!crashIsPending(peer.process))
                    continue;
                ::kill(peer.process, SIGCONT);
            }
            peer.cut_short = savesCore(peer.process);
            wait |= Clock::now() - start <= std::chrono::milliseconds(peer.cut_short ? 1000 : 200);
        }
        if (wait)
            (void)::poll(nullptr, 0, 1);
    }
    for (const auto &peer : impl_->peers)
        if (peer.running)
            ::kill(peer.process, SIGKILL);
}

auto Hub::processesGone() -> bool {
    return std::ranges::none_of(impl_->peers, [](const auto &peer) { return peer.running; });
}

void Hub::end() {
    saveCoverage();
    // Only the leader of a group may signal it. This takes what the functions started, and this process too.
    if (::getpgrp() == ::getpid())
        ::kill(0, SIGKILL);
    std::_Exit(0);
}

} // namespace gentest::detail::team
