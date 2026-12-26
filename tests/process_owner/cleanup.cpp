#include <filesystem>
#include <gentest/process.h>
#include <iostream>
#include <stdexcept>
#include <string>

#ifdef GENTEST_WRAP_KILL
#include <atomic>
#include <cerrno>
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>

// Inject failures at the OS boundary only in the cleanup test executable.
// Arm one group at a time. Only its owner thread can inject wait errors.
namespace {
std::atomic<bool>  armed{};
thread_local pid_t guardian{};
} // namespace

extern "C" int GENTEST_REAL_KILL(pid_t pid, int signal);
extern "C" int GENTEST_WRAP_KILL(pid_t pid, int signal) {
    // Always deliver the real signal. Leave the forked guardian's own
    // signal path untouched, including its async-signal-safety requirements.
    const auto result = GENTEST_REAL_KILL(pid, signal);
    if (result != 0 || signal != SIGKILL || pid >= -1 || pid == -::getpid() || !armed.exchange(false))
        return result;

    guardian = -pid;
    errno    = EPERM;
    return -1;
}

extern "C" pid_t GENTEST_REAL_WAITPID(pid_t pid, int *status, int options);
extern "C" pid_t GENTEST_WRAP_WAITPID(pid_t pid, int *status, int options) {
    const auto result = GENTEST_REAL_WAITPID(pid, status, options);
    if (!guardian || pid <= 0 || result != pid)
        return result;

    // Reap both real processes before returning distinct failures. A second
    // wait on the child reports ECHILD, invalid guardian options report EINVAL.
    return GENTEST_REAL_WAITPID(pid, status, pid == guardian ? -1 : options);
}
#endif

namespace {
using gentest::Process;
using gentest::ProcessExit;

void require(bool condition, const char *why) {
    if (!condition)
        throw std::runtime_error(why);
}

auto utf8(const std::filesystem::path &path) -> std::string {
    const auto bytes = path.u8string();
    return {bytes.begin(), bytes.end()};
}

void checkRetirement(const gentest::ProcessResult &result) {
#ifdef GENTEST_WRAP_KILL
    const auto &errors = result.cleanupErrors;
    require(errors.size() == 3 && errors[0] == std::errc::operation_not_permitted && errors[1] == std::errc::no_child_process &&
                errors[2] == std::errc::invalid_argument,
            "missing group, child or guardian cleanup failure");

    // This executable owns no unrelated children. A zero return would mean
    // one was still alive, a positive return would mean an unreaped zombie.
    require(::waitpid(-1, nullptr, WNOHANG) == -1 && errno == ECHILD, "child or guardian left behind");
#else
    require(result.cleanupErrors.empty(), "unexpected error retiring the worker");
#endif
}

void check(const std::filesystem::path &root, const char *port) {
    const auto ready = root / "ready";
    const auto stop  = root / "stop";

    // Create a conflicting marker after option validation but before readiness.
    // The controller verifies retirement via EOF independently of wait().
    Process service({.command   = {PROCESS_PYTHON, "-c", R"py(
import pathlib, socket, sys
with socket.create_connection(("127.0.0.1", int(sys.argv[1])), timeout=30) as peer:
    peer.sendall(b"R")
    if peer.recv(1) != b"A":
        raise RuntimeError("no handshake")
    pathlib.Path(sys.argv[2]).touch()
    pathlib.Path(sys.argv[3]).touch()
    peer.recv(1)
)py",
                                   port, utf8(stop), utf8(ready)},
                     .readyFile = ready,
                     .stopFile  = stop});
    require(service.waitReady(), "worker failed before creating the conflicting marker");
#ifdef GENTEST_WRAP_KILL
    armed = true;
#endif
    const auto &failed = service.stop();
    require(failed.exit == ProcessExit::supervisionFailed && failed.ready && !failed.success() &&
                failed.diagnostic.find("create process stop marker") != std::string::npos,
            "cleanup replaced the initiating stop-marker failure");
    checkRetirement(failed);

#ifdef GENTEST_WRAP_KILL
    // A natural status must survive cleanup too, even when it would otherwise
    // indicate success.
    armed = true;
    Process     normal({.command = {PROCESS_PYTHON, "-c", "raise SystemExit(0)"}});
    const auto &exited = normal.wait();
    require(exited.exit == ProcessExit::exited && exited.status == 0 && exited.ready && !exited.success(),
            "cleanup failure changed or silently passed a natural exit");
    checkRetirement(exited);
#endif
}

// The controller kills this process. Only the guardian is left to retire the worker.
void runUntilKilled(const char *port) {
    Process worker({.command = {PROCESS_PYTHON, "-c", R"py(
import socket, sys
with socket.create_connection(("127.0.0.1", int(sys.argv[1])), timeout=30) as peer:
    peer.settimeout(None)
    peer.sendall(b"R")
    while peer.recv(1):
        pass
)py",
                                port}});
    (void)worker.wait();
    throw std::runtime_error("the owner outlived its worker");
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 4 && argc != 5)
        return 2;
    try {
        if (argc == 5)
            runUntilKilled(argv[2]);
        check(argv[1], argv[2]);
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
