# Experimental UDP relay

Run two native programs on Linux, Windows or macOS and choose which of their
UDP datagrams are lost, delayed or reordered. The relay sits between them on
`127.0.0.1`, inside your test process.

Build the relay from source. Installed packages omit it. Its API may change.

## Test two programs

Link the test to the relay and to `gentest::process`, and pass the path of the
program you want to run.

```cmake
include(CTest)
set(GENTEST_BUILD_CODEGEN ON)
set(GENTEST_BUILD_UDP_RELAY ON)
add_subdirectory(path/to/gentest gentest)

add_executable(udp_peer peer.cpp)
target_compile_features(udp_peer PRIVATE cxx_std_20)
if(WIN32)
    target_link_libraries(udp_peer PRIVATE ws2_32)
endif()

add_executable(network_tests cases.hpp)
target_link_libraries(network_tests PRIVATE
    gentest::gentest_main gentest::process gentest::udp_relay)
target_compile_definitions(network_tests PRIVATE UDP_PEER="$<TARGET_FILE:udp_peer>")
add_dependencies(network_tests udp_peer)
gentest_attach_codegen(network_tests)
gentest_discover_tests(network_tests)
```

The relay binds its two ports first, so you can pass them to the programs. Each
program binds a port of its own, writes the number to a file and then creates
the file that [`gentest::Process`](../../docs/process.md#start-and-stop-a-service)
waits for. `start()` connects the two sides.

```cpp
#include "gentest/process.h"
#include "gentest/temporary_directory.h"
#include "gentest/test.h"
#include "gentest/udp_relay.h"

using namespace gentest::asserts;
using namespace gentest::harness;
using namespace std::chrono_literals;

[[gentest::test("process/lossy_exchange")]]
inline void lossyExchange(gentest::TemporaryDirectory &work) {
    // Lose request 2, let request 4 overtake request 3 and delay every reply.
    UdpRelay relay({.drop = {2}, .hold = {{.packet = 3, .behind = 1, .limit = 10s}}},
                   {.delay = 50ms});

    auto serverOptions     = peerOptions(work.path(), "server", relay.rightPort());
    serverOptions.stopFile = work.path() / "server.stop";
    gentest::Process server(serverOptions);
    gentest::Process client(peerOptions(work.path(), "client", relay.leftPort(), {"4", "3"}));
    ASSERT_TRUE(server.waitReady() && client.waitReady());

    relay.start(peerPort(work.path(), "client"), peerPort(work.path(), "server"));
    EXPECT_TRUE(client.wait().success());
    EXPECT_TRUE(server.stop().success());

    const auto status = relay.stop();
    EXPECT_TRUE(!status.error);
    EXPECT_EQ(status.leftToRight.received, 4U);
    EXPECT_EQ(status.leftToRight.dropped, 1U);
    EXPECT_EQ(status.leftToRight.reordered, 1U);
}
```

This is part of the `lossy_exchange` case in
[tests/process.hpp](tests/process.hpp), which also defines `peerOptions()` and
`peerPort()` and checks the order and times that the programs logged.
[tests/peer.cpp](tests/peer.cpp) is the program. To run the case from a gentest
checkout:

```bash
cmake --preset=debug-system
cmake --build --preset=debug-system \
    --target gentest_udp_relay_tests
ctest --preset=debug-system \
    -L '^udp_relay$' \
    --no-tests=error \
    --output-on-failure
```

## What the programs need

- Take the address to send to from the test. Only traffic sent to the relay's
  ports is affected.
- Bind an unused port on `127.0.0.1` and tell the test its number. Port 0 lets
  the operating system choose.
- Expect every datagram to come from the relay. The left program sees
  `127.0.0.1:leftPort()` and never the right program's port.

Both programs share the machine's network stack. For separate stacks, kernel
NAT, routing or firewall rules, use the
[Linux network harness](../harness/README.md).

## Choose the faults

Pass one `UdpPolicy` for left to right and one for right to left. Packets are
numbered from 1 in each direction, in the order the relay receives them.
Dropped packets keep their number.

| Field | Effect |
| --- | --- |
| `drop` | Lose the packets with these numbers. |
| `delay` | Send each packet this long after it arrived. |
| `hold` | Send `packet` after `behind` later packets have left. After `limit` (default 1 s) without them, send it anyway. |
| `queueLimit` | Keep at most this many packets waiting, from 1 to 1024 (default 256). Lose new arrivals while the queue is full. |

A packet is never sent early. How late it leaves depends on the machine, but
packets always leave in their scheduled order.

A held packet keeps its place in the queue, so `queueLimit` must exceed the
number of holds. The constructor throws `std::invalid_argument` for that and
for other invalid policies, such as packet number 0 or a packet that is both
dropped and held.

## Check what happened

`status()` returns the counters of both directions while the relay runs, and
`stop()` returns the final ones. A packet that a program has received is
already counted.

| Counter | Meaning |
| --- | --- |
| `received` | Packets from the configured program |
| `forwarded` | Packets the operating system accepted for sending |
| `dropped` | Losses you asked for with `drop` |
| `overflowed` | Losses because the queue was full |
| `sendFailed` | Packets the operating system refused, with the latest reason in `sendError` |
| `discarded` | Packets still waiting when the relay stopped or failed |
| `queued` | Packets waiting now |

`received` always equals the sum of the other six. Three more counters stand
apart from that sum: `reordered` and `holdsExpired` tell you whether each hold
got its later packets or reached its limit, and `unexpected` counts packets
from any other source, which are never numbered or forwarded.

Compare `received` with the number of packets your program sent. The operating
system can lose packets before the relay reads them, for example in a burst of
hundreds. The relay can't count those.

## Failures and shutdown

- **A program exits.** The relay keeps running, and packets for the closed port
  count as `forwarded`. Check the program's own
  [result](../../docs/process.md#run-a-worker-and-check-its-result).
- **A send fails.** That packet counts as `sendFailed`. Forwarding continues.
- **A receive fails or memory runs out.** Forwarding stops in both directions,
  waiting packets count as `discarded`, and `error` in the status holds the
  reason. Always check it.
- **You call `stop()`.** Waiting packets are discarded, not sent, and both ports
  close. To let them arrive, first wait, with a deadline, until `received` matches
  the number your program sent and `queued` is 0. The destructor also stops the
  relay.

Packets sent before `start()` wait in the operating system's buffer and are
forwarded afterwards. Call `start()` once: a second call, or one after
`stop()`, throws `std::logic_error`.

Use the relay from one thread. Only `status()` is safe to call from others.
