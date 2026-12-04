#pragma once

#include "gentest/output_capture.h"
#include "gentest/runner.h"

#include <cstdio>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace output_capture {

void writeNativeStdout(std::string_view text);

[[gentest::test]] inline void stream_writes() {
    std::cout << "before capture\n";
    const auto output = gentest::capture_output([] {
        std::cout << "iostream out\n" << std::flush;
        gentest::require(std::fputs("stdio out\n", stdout) >= 0);
        gentest::require_eq(std::fflush(stdout), 0);
        writeNativeStdout("native out\n");

        std::cerr << "iostream err\n";
        gentest::require(std::fputs("stdio err\n", stderr) >= 0);
        gentest::log("framework log during capture");
    });

    gentest::expect_eq(output.stdout_text, "iostream out\nstdio out\nnative out\n");
    gentest::expect_eq(output.stderr_text, "iostream err\nstdio err\n");
    writeNativeStdout("native stdout restored\n");
    std::cerr << "stderr restored\n";
}

[[gentest::test]] inline void nested_and_throwing() {
    struct ProbeException : std::exception {};

    const auto outer = gentest::capture_output([] {
        gentest::require(std::fputs("outer before\n", stdout) >= 0);
        const auto inner = gentest::capture_output([] {
            gentest::require(std::fputs("inner out\n", stdout) >= 0);
            gentest::require(std::fputs("inner err\n", stderr) >= 0);
        });
        gentest::expect_eq(inner.stdout_text, "inner out\n");
        gentest::expect_eq(inner.stderr_text, "inner err\n");

        try {
            (void)gentest::capture_output([] {
                std::cout << "discarded on exception\n";
                gentest::require(std::fputs("discarded error\n", stderr) >= 0);
                throw ProbeException{};
            });
            gentest::fail("capture must propagate the callback exception");
        } catch (const ProbeException &) {
            gentest::require(std::fputs("outer after\n", stdout) >= 0);
            gentest::require(std::fputs("outer err\n", stderr) >= 0);
        }
    });

    gentest::expect_eq(outer.stdout_text, "outer before\nouter after\n");
    gentest::expect_eq(outer.stderr_text, "outer err\n");
}

[[gentest::test]] inline void worker_writes_and_competing_capture() {
    bool       rejected = false;
    bool       wrote    = false;
    const auto output   = gentest::capture_output([&] {
        std::jthread worker([&] {
            try {
                (void)gentest::capture_output([] {});
            } catch (const std::logic_error &) { rejected = true; }
            wrote = std::fputs("worker error stream\n", stderr) >= 0;
        });
        worker.join();
    });

    gentest::expect_true(rejected);
    gentest::expect_true(wrote);
    gentest::expect(output.stdout_text.empty());
    gentest::expect_eq(output.stderr_text, "worker error stream\n");
}

[[gentest::test]] inline void large_binary_write() {
    const std::string bytes(std::size_t{256} * 1024, '\0');
    const auto        output =
        gentest::capture_output([&] { gentest::require_eq(std::fwrite(bytes.data(), 1, bytes.size(), stdout), bytes.size()); });
    gentest::expect_eq(output.stdout_text, bytes);
    gentest::expect(output.stderr_text.empty());
}

#ifndef _WIN32
[[gentest::test]] inline void inherited_child_output() {
    const auto output = gentest::capture_output([] {
        const auto child = ::fork();
        if (child == 0) {
            constexpr std::string_view text = "child output\n";
            const auto                 n    = ::write(STDOUT_FILENO, text.data(), text.size());
            ::_exit(std::cmp_equal(n, text.size()) ? 0 : 1);
        }

        gentest::require(child > 0);
        int status = 0;
        gentest::require_eq(::waitpid(child, &status, 0), child);
        gentest::expect(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    });
    gentest::expect_eq(output.stdout_text, "child output\n");
}
#endif

[[gentest::test]] inline auto async_log() -> gentest::awaitable<> {
    const auto output = gentest::capture_output([] {
        gentest::require(std::fputs("async app output\n", stdout) >= 0);
        gentest::log("async framework log");
    });
    gentest::expect_eq(output.stdout_text, "async app output\n");
    gentest::expect(output.stderr_text.empty());
    co_return;
}

[[gentest::test]] inline void assertion_failure() {
    (void)gentest::capture_output([] {
        gentest::require(std::fputs("captured bytes from failed case\n", stdout) >= 0);
        gentest::log("framework log from failed case");
        gentest::require(false, "failure inside capture");
    });
}

struct MeasurementSetup : gentest::FixtureSetup {
    void setUp() override {
        const auto output = gentest::capture_output([] {
            gentest::require(std::fputs("app stderr in measurement setup\n", stderr) >= 0);
            gentest::log("measurement setup log");
        });
        gentest::expect_eq(output.stderr_text, "app stderr in measurement setup\n");
        gentest::expect(output.stdout_text.empty());
    }
};

[[using gentest: bench("measured"), bench_once]] inline void measured(MeasurementSetup &) {}

} // namespace output_capture
