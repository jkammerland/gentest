#include "supervise/process.h"

#ifndef _WIN32
#include <cerrno>
#include <climits>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <gentest/process.h>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace std::chrono_literals;
using gentest::Process;
using gentest::ProcessExit;

namespace {
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

auto utf8(const std::filesystem::path &path) -> std::string {
    const auto bytes = path.u8string();
    return {bytes.begin(), bytes.end()};
}

#ifndef _WIN32
void checkGuardianFallback() {
    using namespace gentest::supervisor;

    // Simulate each unlimited sysconf result without wrapping system calls.
    for (const auto limit : {-1L, LONG_MAX}) {
        // Interleave launches so both writers are present at fork. The
        // second guardian must let the first see EOF when the owner dies.
        const auto first  = makeGuardianPipe(limit);
        const auto second = makeGuardianPipe(limit);
        require(first.last >= first.writer && second.last >= second.writer && second.last < INT_MAX, "invalid guardian descriptor range");

        // Exercise the explicit close as well as the range fallback.
        const int writer = ::fcntl(second.writer, F_DUPFD, second.last + 1);
        require(writer > second.last, "cannot relocate guardian test writer");
        const auto child = ::fork();
        require(child >= 0, "cannot fork guardian test");
        if (child == 0) {
            closeGuardianDescriptors(writer, second.last);
            const auto closed = [](int fd) { return ::fcntl(fd, F_GETFD) == -1 && errno == EBADF; };
            ::_exit(closed(first.writer) && closed(second.writer) && closed(writer) ? 0 : 1);
        }

        ::close(writer);
        ::close(second.writer);
        ::close(second.reader);
        ::close(first.writer);
        ::close(first.reader);
        int status{};
        require(::waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0, "guardian left a writer open");
    }
}
#endif

void checkDeadlines() {
    using namespace gentest::supervisor;
    const Clock::time_point start{};

    // Stop arrives on the second poll. Time spent checking markers must
    // come out of the remaining grace period, even when it is below 1 ms.
    for (const auto exitAt : {11ms, 12ms}) {
        auto       current = start;
        Deadlines  deadlines{.active = start + 1s};
        const auto nextDeadline = [&] {
            if (current == start + 10ms) {
                deadlines.stop = current + 1ms;
                current += 250us;
            }
            return deadlines.earliest();
        };

        std::vector<Clock::duration> waits;
        const auto                   poll = [&](Clock::duration delay) {
            waits.push_back(delay);
            current += delay;
            return current >= start + exitAt;
        };

        const bool exited        = waitForExit(nextDeadline, 10ms, poll, [&] { return current; });
        auto       expectedWaits = std::vector<Clock::duration>{0ms, 10ms, 750us};
        if (exitAt == 12ms)
            expectedWaits.emplace_back(0ms);
        require(waits == expectedWaits, "poll exceeded stop grace");
        require(exited == (exitAt == 11ms), "observable exit should win at the deadline");
    }

    // A delayed wakeup alone does not tell us when the child exited.
    for (const bool completed : {true, false}) {
        auto       current = start;
        const auto poll    = [&](Clock::duration delay) {
            if (delay == 0ms)
                return false;
            current += delay + 2ms;
            return completed;
        };
        const bool exited = waitForExit([&] { return start + 1ms; }, 10ms, poll, [&] { return current; });
        require(exited == completed && current == start + 3ms, "late wakeup lost the observable exit state");
    }

    // Marker I/O can cross the deadline after the last process poll. An exit
    // visible afterward must win without granting another wait.
    for (const bool completed : {true, false}) {
        auto       current      = start;
        const auto nextDeadline = [&] {
            current += 2ms;
            return start + 1ms;
        };
        std::vector<Clock::duration> waits;
        const auto                   poll = [&](Clock::duration delay) {
            waits.push_back(delay);
            current += delay;
            return completed && current >= start + 1ms;
        };

        const bool exited = waitForExit(nextDeadline, 10ms, poll, [&] { return current; });
        require(exited == completed, "marker I/O lost the observable exit state");
        require(waits == std::vector<Clock::duration>{0ms, 0ms} && current == start + 2ms, "deadline recheck granted another wait");
    }

    // An active work deadline can be earlier than the stop deadline.
    const Deadlines deadlines{.active = start + 2ms, .stop = start + 5ms};
    auto            current = start;
    const auto      poll    = [&](Clock::duration delay) {
        current += delay;
        return false;
    };
    const bool exited = waitForExit([&] { return deadlines.earliest(); }, 10ms, poll, [&] { return current; });
    require(!exited && current == start + 2ms, "stop grace extended the active deadline");
}

void checkStreams(const std::filesystem::path &root, unsigned long port, const char *systemRoot) {
    using gentest::ProcessStream;
    const auto                         program = R"(
import os, pathlib, sys
assert pathlib.Path.cwd().samefile(sys.argv[1])
assert not sys.stdin.buffer.read()
assert os.environ["CHILD"] == "with spaces=value"
assert "SHOULD_NOT_INHERIT" not in os.environ
sys.stdout.buffer.write(b"output\x00" + b"a"*262144)
sys.stderr.buffer.write(b"error" + b"b"*262144)
)";
    const auto                         parent  = std::filesystem::current_path();
    std::map<std::string, std::string> environment{{"CHILD", "with spaces=value"}};
    if (*systemRoot)
        environment.emplace("SystemRoot", systemRoot);
    Process     child({.command          = {PROCESS_PYTHON, "-c", program, utf8(root)},
                       .workingDirectory = root,
                       .environment      = environment,
                       .nullInput        = true,
                       .standardOutput   = ProcessStream::capture,
                       .standardError    = ProcessStream::capture,
                       .captureLimit     = 8});
    const auto &result = child.wait();
    require(result.success(), "configured launch failed");
    require(result.standardOutput.bytes == std::string("output\0a", 8) && result.standardOutput.truncated, "stdout limit");
    require(result.standardError.bytes == "errorbbb" && result.standardError.truncated, "stderr limit");
    require(std::filesystem::current_path() == parent, "parent directory changed");

    Process     discard({.command        = {PROCESS_PYTHON, "-c", "import os; os.write(1,b'secret'); os.write(2,b'exact')"},
                         .standardOutput = ProcessStream::discard,
                         .standardError  = ProcessStream::capture,
                         .captureLimit   = 5});
    const auto &exact = discard.wait();
    require(exact.success() && exact.standardOutput.bytes.empty() && !exact.standardOutput.truncated &&
                exact.standardError.bytes == "exact" && !exact.standardError.truncated,
            "stream isolation or exact limit");

    const auto  marker = root / "writer";
    Process     writer({.command        = {PROCESS_PYTHON, "-c", R"(
import os, pathlib, sys
os.write(1,b'first')
pathlib.Path(sys.argv[1]).touch()
while True:
    os.write(1,b'x'*8192)
)",
                                           utf8(marker)},
                        .readyFile      = marker,
                        .timeout        = 250ms,
                        .standardOutput = ProcessStream::capture,
                        .captureLimit   = 5});
    const auto &deadline = writer.wait();
    require(deadline.exit == ProcessExit::timedOut && deadline.standardOutput.bytes == "first" && deadline.standardOutput.truncated,
            "writer starved deadline");

    // With only one drain per timer tick, a verbose writer stalls on a full pipe.
#ifdef _WIN32
    const auto mebibytes = "32";
#else
    const auto mebibytes = "256";
#endif
    Process     verbose({.command        = {PROCESS_PYTHON, "-c", R"(
import sys
chunk = b'x' * (1 << 20)
for _ in range(int(sys.argv[1])):
    sys.stdout.buffer.write(chunk)
)",
                                            mebibytes},
                         .timeout        = 6s,
                         .standardOutput = ProcessStream::capture});
    const auto &drained = verbose.wait();
    require(drained.success() && drained.standardOutput.bytes == std::string(65536, 'x') && drained.standardOutput.truncated,
            "capture delayed a verbose child past its timeout");

    // The root exits while a descendant retains both writers. The owner
    // must retire the group before finishing the capture.
    Process     tree({.command        = {PROCESS_PYTHON, "-c", R"py(
import pathlib, subprocess, sys, time
program = """
import pathlib, socket, sys
with socket.create_connection(('127.0.0.1', int(sys.argv[1])), timeout=30) as peer:
    peer.sendall(b'R')
    if peer.recv(1) != b'A':
        raise RuntimeError("no handshake")
    pathlib.Path(sys.argv[2]).touch()
    peer.recv(1)
"""
child = subprocess.Popen([sys.executable, "-c", program, *sys.argv[1:]], stdout=sys.stdout, stderr=sys.stderr)
while not pathlib.Path(sys.argv[2]).exists():
    if child.poll() is not None:
        raise RuntimeError("descendant exited before handshake")
    time.sleep(0.01)
sys.stdout.buffer.write(b"root")
)py",
                                         std::to_string(port), utf8(root / "connected")},
                      .standardOutput = ProcessStream::capture,
                      .standardError  = ProcessStream::capture});
    const auto &retired = tree.wait();
    require(retired.success() && retired.standardOutput.bytes == "root" && !retired.standardOutput.truncated, "inherited pipes");
}

// A test can change the environment or directory in a scope that ends right
// after the constructor. The child must start with the scoped values.
void checkInheritance(const std::filesystem::path &root) {
    struct Scope {
        std::filesystem::path previous = std::filesystem::current_path();

        explicit Scope(const std::filesystem::path &directory) {
            require(assign("on"), "cannot set the scoped variable");
            std::filesystem::current_path(directory);
        }
        ~Scope() {
            std::error_code ignored;
            std::filesystem::current_path(previous, ignored);
            assign("");
        }
        Scope(const Scope &)            = delete;
        Scope &operator=(const Scope &) = delete;

        static bool assign(const char *value) {
#ifdef _WIN32
            return ::_putenv_s("SCOPED", value) == 0;
#else
            return (*value ? ::setenv("SCOPED", value, 1) : ::unsetenv("SCOPED")) == 0;
#endif
        }
    };

    const auto program = "import os, pathlib, sys\n"
                         "scoped = os.environ.get('SCOPED') == 'on' and pathlib.Path.cwd().samefile(sys.argv[1])\n"
                         "raise SystemExit(0 if scoped else 3)";
    const auto launch  = [&] {
        const Scope scope(root);
        return Process({.command = {PROCESS_PYTHON, "-c", program, utf8(root)}});
    };
    require(launch().wait().success(), "child missed the environment or directory of its constructor");
}

void check(const std::filesystem::path &root) {
    auto       ready   = root / "ready";
    auto       stop    = root / "stop";
    const auto blocked = "import threading; threading.Event().wait()";
    const auto service = "import pathlib, sys, threading; pathlib.Path(sys.argv[1]).touch(); threading.Event().wait()";

    Process missing({.command = {utf8(root / "absent")}});
    require(!missing.waitReady() && missing.wait().exit == ProcessExit::launchFailed && !missing.wait().diagnostic.empty(),
            "missing command did not report launch failure");

    Process early({.command = {PROCESS_PYTHON, "-c", "raise SystemExit(0)"}, .readyFile = ready});
    require(!early.waitReady() && !early.wait().success() && early.wait().exit == ProcessExit::exited, "early exit was treated as ready");

#ifndef _WIN32
    const auto alias = root / "alias";
    std::filesystem::create_directory_symlink(root, alias);
    const auto marker = root / "marker";
    Process    invalid({.command   = {PROCESS_PYTHON, "-c", "import pathlib,sys; pathlib.Path(sys.argv[1]).touch()", utf8(marker)},
                        .readyFile = marker,
                        .stopFile  = alias / "marker"});
    require(invalid.wait().exit == ProcessExit::supervisionFailed && !invalid.ready(), "aliased marker accepted");

    Process crashed({.command = {PROCESS_PYTHON, "-c", "import os, signal; os.kill(os.getpid(), signal.SIGKILL)"}});
    require(crashed.wait().exit == ProcessExit::signaled && crashed.wait().status == SIGKILL, "lost child termination signal");
#else
    Process crashed({.command = {PROCESS_PYTHON, "-c", "import ctypes; ctypes.windll.kernel32.ExitProcess(0xC0000005)"}});
    require(crashed.wait().exit == ProcessExit::exited && crashed.wait().status == 0xC0000005UL, "lost Windows exception status");
#endif

    Process silent({.command = {PROCESS_PYTHON, "-c", blocked}, .readyFile = ready, .startupTimeout = 250ms});
    require(silent.wait().exit == ProcessExit::startupTimeout && silent.wait().cleanupErrors.empty(), "startup timeout lost");

    Process running({.command = {PROCESS_PYTHON, "-c", service, utf8(ready)}, .readyFile = ready, .stopFile = stop, .grace = 200ms});
    require(running.waitReady(), "service did not start");
    Process second({.command = {PROCESS_PYTHON, "-c", blocked}, .timeout = 250ms});
    require(second.wait().exit == ProcessExit::timedOut, "work timeout lost");
    require(!running.finished(), "second owner stopped first service");
    running.requestStop();
    require(running.stop().exit == ProcessExit::forcedStop && running.wait().cleanupErrors.empty() && std::filesystem::exists(stop),
            "ignored stop did not force cleanup");

    // An exception during startup of another worker must retire the service.
    const auto signal = root / "cancel";
    const auto ack    = root / "ack";
    try {
        Process owned({.command  = {PROCESS_PYTHON, "-c", R"(
import pathlib, sys, time
stop, ack = map(pathlib.Path, sys.argv[1:])
while not stop.exists():
    time.sleep(0.01)
ack.touch()
)",
                                    utf8(signal), utf8(ack)},
                       .stopFile = signal,
                       .grace    = 5s});
        require(owned.waitReady(), "first worker did not launch");
        Process rejected({.command = {PROCESS_PYTHON}, .readyFile = ready});
        throw std::runtime_error("stale marker accepted");
    } catch (const std::invalid_argument &) { require(std::filesystem::exists(ack), "unwinding did not join the first worker"); }
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 4)
        return 2;
    try {
#ifndef _WIN32
        checkGuardianFallback();
#endif
        checkDeadlines();
        checkInheritance(argv[1]);
        check(argv[1]);
        checkStreams(argv[1], std::stoul(argv[2]), argv[3]);
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
