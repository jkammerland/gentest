#include "socket.h"

#include <exception>
#include <gentest/udp_relay.h>
#include <iostream>

// One lost packet and one delivered packet exercise the sockets, the thread and
// the policy without the Gentest runner.
int main() try {
    using namespace std::chrono_literals;
    const udp_relay_tests::UdpSocket left, right;
    gentest::UdpRelay                relay({.match = [](std::string_view payload) { return payload == "lost"; }, .drop = {1}});
    relay.start(right.port());
    left.send(relay.leftPort(), "lost");
    left.send(relay.leftPort(), "kept");

    const auto arrival = right.receive(10s);
    const auto status  = relay.stop();
    if (!arrival || arrival->payload != "kept" || !status.success() || status.leftToRight.dropped != 1) {
        std::cerr << "Unexpected relay result: received=" << status.leftToRight.received << " dropped=" << status.leftToRight.dropped
                  << " error=" << status.error.message() << '\n';
        return 1;
    }
    // A cut on one path must leave an independent path to the same peer open.
    const udp_relay_tests::UdpSocket backup;
    gentest::UdpNetwork              network;
    const auto a = network.addPeer(left.port()), b = network.addPeer(right.port()), c = network.addPeer(backup.port());
    network.addLink(a, b);
    network.addLink(c, b);
    network.addLink(b, a);
    network.setBlocked({{.from = a, .to = b}, {.from = b, .to = a}}, true);
    network.start();

    left.send(b, "lost");
    backup.send(b, "backup");
    const auto viaBackup = right.receive(10s);
    const auto deadline  = std::chrono::steady_clock::now() + 10s;
    if (!network.waitUntil(deadline, [&](const auto &current) { return current.link(a, b).dropped == 1; })) {
        std::cerr << "The blocked link never dropped a packet\n";
        return 1;
    }

    network.setPolicy(a, b, {.drop = {1}});
    network.setBlocked({{.from = a, .to = b}, {.from = b, .to = a}}, false);
    left.send(b, "lost after recovery");
    left.send(b, "restored");
    const auto restored    = right.receive(10s);
    const auto finalStatus = network.stop();
    if (!viaBackup || viaBackup->source != c || viaBackup->payload != "backup" || !restored || restored->source != a ||
        restored->payload != "restored" || !finalStatus.success() || finalStatus.unexpected != 0 || finalStatus.link(a, b).dropped != 2 ||
        finalStatus.link(a, b).forwarded != 1 || finalStatus.link(c, b).forwarded != 1) {
        std::cerr << "Unexpected network result\n";
        return 1;
    }
    return 0;
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
