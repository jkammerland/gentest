#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <gentest/process.h>
#include <gentest/temporary_directory.h>
#include <gentest/test.h>
#include <gentest/udp_relay.h>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace udp_relay_examples {
using namespace gentest::asserts;
using namespace std::chrono_literals;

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

    // Either reply can arrive first. Wait until the network has handled both.
    ASSERT_TRUE(net.waitUntil(std::chrono::steady_clock::now() + 10s, [&](const gentest::UdpNetworkStatus &status) {
        return status.link(primary, client).dropped == 1 && status.link(backup, client).forwarded == 1;
    }));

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

[[gentest::test]]
inline void isolates_one_subscriber(gentest::TemporaryDirectory &work) {
    const auto launch = [&](const char *name, std::initializer_list<std::uint16_t> ports = {}) {
        const auto               file = work.path() / name;
        std::vector<std::string> command{PYTHON, PROGRAMS "/fanout.py", name, utf8(file)};
        for (const auto port : ports) {
            command.push_back(std::to_string(port));
        }
        return gentest::Process({.command = std::move(command), .readyFile = file, .timeout = 30s});
    };

    // Start the subscribers first so B can send to their proxy ports.
    gentest::UdpNetwork net;
    auto                subscriberC = launch("C");
    auto                subscriberD = launch("D");
    auto                subscriberE = launch("E");
    ASSERT_TRUE(subscriberC.waitReady());
    ASSERT_TRUE(subscriberD.waitReady());
    ASSERT_TRUE(subscriberE.waitReady());
    const auto c = net.addPeer(readPort(work.path() / "C"));
    const auto d = net.addPeer(readPort(work.path() / "D"));
    const auto e = net.addPeer(readPort(work.path() / "E"));

    // A publishes to B. B acknowledges each frame over a separate relay.
    gentest::UdpRelay resume;
    auto              helper = launch("B", {c, d, e, resume.leftPort()});
    ASSERT_TRUE(helper.waitReady());
    const auto helperPort = readPort(work.path() / "B");
    const auto b          = net.addPeer(helperPort);

    auto publisher = launch("A", {b, resume.rightPort()});
    ASSERT_TRUE(publisher.waitReady());
    const auto publisherPort = readPort(work.path() / "A");
    const auto a             = net.addPeer(publisherPort);

    net.addLink(a, b);
    for (const auto subscriber : {c, d, e}) {
        net.addLink(b, subscriber);
        net.addLink(subscriber, b);
    }
    net.setBlocked({{.from = b, .to = c}, {.from = c, .to = b}}, true);
    net.start();

    // D and E must acknowledge the first frame while C is still isolated.
    ASSERT_TRUE(net.waitUntil(std::chrono::steady_clock::now() + 10s, [&](const gentest::UdpNetworkStatus &status) {
        return status.link(b, c).dropped == 1 && status.link(d, b).forwarded == 1 && status.link(e, b).forwarded == 1;
    }));
    net.setBlocked({{.from = b, .to = c}, {.from = c, .to = b}}, false);
    resume.start(helperPort, publisherPort);

    // Each subscriber checks its complete sequence through the end marker.
    EXPECT_TRUE(publisher.wait().success());
    EXPECT_TRUE(helper.wait().success());
    EXPECT_TRUE(subscriberC.wait().success());
    EXPECT_TRUE(subscriberD.wait().success());
    EXPECT_TRUE(subscriberE.wait().success());
    EXPECT_TRUE(resume.stop().success());

    const auto status = net.stop();
    EXPECT_TRUE(status.success());
    EXPECT_EQ(status.unexpected, 0U);
    EXPECT_EQ(status.link(a, b).forwarded, 2U);
    EXPECT_EQ(status.link(b, c).dropped, 1U);

    // B sends an end marker in addition to the frames.
    for (const auto subscriber : {c, d, e}) {
        const auto frames = subscriber == c ? 1U : 2U;
        EXPECT_EQ(status.link(b, subscriber).forwarded, frames + 1U);
        EXPECT_EQ(status.link(subscriber, b).forwarded, frames);
    }
}
} // namespace udp_relay_examples
