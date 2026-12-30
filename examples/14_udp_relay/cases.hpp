#pragma once

#include <fstream>
#include <gentest/process.h>
#include <gentest/temporary_directory.h>
#include <gentest/test.h>
#include <gentest/udp_relay.h>

namespace udp_relay_examples {
using namespace gentest::asserts;

inline auto utf8(const std::filesystem::path &path) -> std::string {
    const auto bytes = path.u8string();
    return {bytes.begin(), bytes.end()};
}

// CMake sets PYTHON to the interpreter path and PROGRAMS to the script directory.
[[gentest::test]]
inline void retries_lost_request(gentest::TemporaryDirectory &work) {
    // Lose the first packet that carries request 3.
    gentest::UdpRelay relay({
        .match = [](std::string_view payload) { return payload == "request 3"; },
        .drop  = {1},
    });

    // The server picks its port and writes the number to a file.
    const auto       portFile = work.path() / "port";
    gentest::Process server({.command = {PYTHON, PROGRAMS "/server.py", utf8(portFile)}, .readyFile = portFile});
    ASSERT_TRUE(server.waitReady());
    std::uint16_t port{};
    std::ifstream(portFile) >> port;
    relay.start(port);

    // The client succeeds once every request has its reply.
    gentest::Process client({.command = {PYTHON, PROGRAMS "/client.py", std::to_string(relay.leftPort())}});
    EXPECT_TRUE(client.wait().success());

    const auto status = relay.stop();
    EXPECT_TRUE(status.success());
    EXPECT_EQ(status.leftToRight.dropped, 1U);
}
} // namespace udp_relay_examples
