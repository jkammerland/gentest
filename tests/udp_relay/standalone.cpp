#include "socket.h"

#include <gentest/udp_relay.h>
#include <iostream>

// One lost packet and one delivered packet exercise the sockets, the thread and
// the policy without the Gentest runner.
int main() {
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
    return 0;
}
