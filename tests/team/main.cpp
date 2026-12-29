// Prepares its processes as the script asks, or breaks them before gentest::run_all_tests() gets to them.

#include "gentest/log_sink.h"
#include "gentest/runner.h"
#include "gentest/team.h"
#include "system.h"

#include <csignal>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>

#if defined(_WIN32)
#include <io.h>
#endif

namespace {

void writeGarbage([[maybe_unused]] std::string_view mode) {
    const char garbage[] = "\xff\xff\xff\xffnot a message";
#if defined(_WIN32)
    // "member:<token>:<handle>"
    const auto handle  = reinterpret_cast<HANDLE>(std::stoull(std::string(mode.substr(mode.rfind(':') + 1))));
    OVERLAPPED request = {};
    request.hEvent     = ::CreateEventA(nullptr, TRUE, FALSE, nullptr);
    DWORD written      = 0;
    if (!::WriteFile(handle, garbage, sizeof(garbage), nullptr, &request))
        ::GetOverlappedResult(handle, &request, &written, TRUE);
#else
    (void)!::write(3, garbage, sizeof(garbage));
#endif
}

// What the handler of SIGABRT writes. It must not format or allocate anything itself.
std::string handled;

void onAbort(int) {
#if defined(_WIN32)
    (void)::_write(1, handled.data(), static_cast<unsigned>(handled.size()));
#else
    (void)!::write(1, handled.data(), handled.size());
#endif
}

// Only one of several processes is broken: the one that makes this directory.
auto isFirst() -> bool { return std::filesystem::create_directory(team::environment("TEAM_TEST_FAULT_MARKER")); }

} // namespace

auto main(int argc, char **argv) -> int {
#if !defined(_WIN32)
    const auto child = team::environment("TEAM_TEST_SIGCHLD");
    sigset_t   signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGCHLD);
    if (child == "blocked")
        (void)::pthread_sigmask(SIG_BLOCK, &signals, nullptr);
    if (child == "ignored")
        (void)std::signal(SIGCHLD, SIG_IGN);

    // As a program does that becomes a service.
    if (!team::environment("TEAM_TEST_CLOSES").empty())
        for (int descriptor = 3; descriptor < 256; ++descriptor)
            ::close(descriptor);

    // Another function has the place of the one that a library added after main() started.
    if (!team::environment("TEAM_TEST_OTHER_FUNCTION").empty() && team::environment("GENTEST_PRIVATE_TEAM_MODE").starts_with("member:"))
        gentest::detail::team::registerFunction([](const gentest::detail::team::Bytes &) { team::say("started", team::processId()); },
                                                "other");
#endif
    if (!team::environment("TEAM_TEST_HANDLES_ABORT").empty()) {
        handled = "handled=" + std::to_string(team::processId()) + "\n";
        (void)std::signal(SIGABRT, &onAbort);
    }
    if (!team::environment("TEAM_TEST_PRINTS").empty())
        std::cout << "printed by main()\n" << std::flush;

    // It is there in every process of a team, because main() runs in each.
    if (!team::environment("TEAM_TEST_SINK").empty())
        (void)gentest::add_log_sink(gentest::make_ostream_log_sink(std::cerr));

    const auto mode  = team::environment("GENTEST_PRIVATE_TEAM_MODE");
    const auto fault = team::environment("TEAM_TEST_FAULT"); // "member hangs"
    const auto space = fault.find(' ');
    if (!mode.empty() && space != std::string::npos && mode.starts_with(fault.substr(0, space) + ":") && isFirst()) {
        const auto what = fault.substr(space + 1);
        if (what == "exits")
            return 0;
        if (what == "aborts") {
#if defined(_WIN32)
            ::_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT); // No dialog.
#endif
            std::abort();
        }
        if (what == "is killed")
            team::killProcess(team::processId());
        if (what == "hangs")
            team::nap(20 * 1000); // Longer than the test waits, but not for ever if that was interrupted.
        if (what == "sends garbage") {
            writeGarbage(mode);
            team::nap(20 * 1000); // Longer than the test waits, but not for ever if that was interrupted.
        }
    }
    return gentest::run_all_tests(argc, argv);
}
