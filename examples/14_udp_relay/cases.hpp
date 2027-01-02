#pragma once

#include <fstream>
#include <gentest/process.h>
#include <gentest/temporary_directory.h>
#include <gentest/test.h>
#include <gentest/udp_relay.h>
#include <thread>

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

inline auto readPort(const std::filesystem::path &file) -> std::uint16_t {
    std::uint16_t port{};
    std::ifstream(file) >> port;
    return port;
}

[[gentest::test]]
inline void uses_backup_during_outage(gentest::TemporaryDirectory &work) {
    const auto       primaryFile = work.path() / "primary";
    const auto       backupFile  = work.path() / "backup";
    gentest::Process primaryServer({.command = {PYTHON, PROGRAMS "/server.py", utf8(primaryFile)}, .readyFile = primaryFile});
    gentest::Process backupServer({.command = {PYTHON, PROGRAMS "/server.py", utf8(backupFile)}, .readyFile = backupFile});
    ASSERT_TRUE(primaryServer.waitReady());
    ASSERT_TRUE(backupServer.waitReady());

    // Give the client each server's proxy port. Its requests wait there until start().
    gentest::UdpNetwork net;
    const auto          primary    = net.addPeer(readPort(primaryFile));
    const auto          backupPort = readPort(backupFile);
    const auto          backup     = net.addPeer(backupPort);
    const auto          clientFile = work.path() / "client";
    gentest::UdpRelay   resume;
    gentest::Process    clientProgram({
        .command   = {PYTHON, PROGRAMS "/backup_client.py", utf8(clientFile), std::to_string(primary), std::to_string(backup),
                      std::to_string(resume.leftPort())},
        .readyFile = clientFile,
    });
    ASSERT_TRUE(clientProgram.waitReady());
    const auto clientPort = readPort(clientFile);
    const auto client     = net.addPeer(clientPort);

    // Only replies from the primary are blocked.
    for (const auto server : {primary, backup}) {
        net.addLink(client, server);
        net.addLink(server, client);
    }
    net.setBlocked(primary, client, true);
    net.start();

    // Either reply can arrive first. The client process has a deadline.
    while (!clientProgram.finished()) {
        const auto status = net.status();
        if (status.link(primary, client).dropped == 1 && status.link(backup, client).forwarded == 1) {
            break;
        }
        std::this_thread::yield();
    }
    ASSERT_FALSE(clientProgram.finished());

    // The client waits for a separate echo before trying the primary again.
    net.setBlocked(primary, client, false);
    resume.start(clientPort, backupPort);
    EXPECT_TRUE(clientProgram.wait().success());
    EXPECT_TRUE(resume.stop().success());

    const auto status = net.stop();
    EXPECT_TRUE(status.success());
    EXPECT_EQ(status.unexpected, 0U);
    EXPECT_EQ(status.link(client, primary).forwarded, 2U);
    EXPECT_EQ(status.link(primary, client).dropped, 1U);
    EXPECT_EQ(status.link(primary, client).forwarded, 1U);
    EXPECT_EQ(status.link(client, backup).forwarded, 1U);
    EXPECT_EQ(status.link(backup, client).forwarded, 1U);
}
} // namespace udp_relay_examples
