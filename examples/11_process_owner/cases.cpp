#include "cases.hpp"

#include <gentest/process.h>

using namespace std::chrono_literals;
using namespace gentest::asserts;

namespace process_examples {
namespace {
auto utf8(const std::filesystem::path &path) -> std::string {
    const auto bytes = path.u8string();
    return {bytes.begin(), bytes.end()};
}
} // namespace

// CMake sets PROCESS_PYTHON to the Python interpreter path.
void service(gentest::TemporaryDirectory &work) {
    const auto       ready   = work.path() / "ready";
    const auto       stop    = work.path() / "stop";
    const auto       program = R"(
import pathlib, sys, time
ready, stop = map(pathlib.Path, sys.argv[1:])
ready.touch(exist_ok=False)
while not stop.exists():
    time.sleep(0.01)
)";
    gentest::Process child({.command = {PROCESS_PYTHON, "-c", program, utf8(ready), utf8(stop)}, .readyFile = ready, .stopFile = stop});
    ASSERT_TRUE(child.waitReady());
    EXPECT_TRUE(child.stop().success());
}

gentest::awaitable<void> async_worker() {
    gentest::Process child({.command = {PROCESS_PYTHON, "-c", "raise SystemExit(7)"}});
    while (!child.finished())
        co_await gentest::async::sleep_for(2ms);

    const auto &result = child.wait();
    ASSERT_TRUE(result.exit == gentest::ProcessExit::exited);
    EXPECT_EQ(result.status, 7UL);
}
} // namespace process_examples
