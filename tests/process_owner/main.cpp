#include <chrono>
#include <csignal>
#include <filesystem>
#include <gentest/process.h>
#include <iostream>
#include <stdexcept>
#include <string>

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
    if (argc != 2)
        return 2;
    try {
        check(argv[1]);
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
