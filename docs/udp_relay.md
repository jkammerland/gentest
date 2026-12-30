# Testing over a lossy UDP link

Use `gentest::UdpRelay` to run two programs on Linux, Windows or macOS and
choose which of their UDP packets are lost, delayed or reordered. The relay
sits between them on `127.0.0.1`, inside your test process.

## Lose a request

The [relay example](../examples/14_udp_relay/) runs a client that retries until
each of its requests is answered. From the repository root, with gentest
installed and visible to CMake:

```bash
cmake \
  -S examples/14_udp_relay \
  -B build/udp_relay \
  -G Ninja
cmake --build build/udp_relay
ctest \
  --test-dir build/udp_relay \
  --output-on-failure
```

For your own test target, link `gentest::udp_relay` and
[`gentest::process`](process.md) alongside `gentest::gentest_main`.

```cpp
// This example gets PYTHON and PROGRAMS from CMake and utf8() from cases.hpp.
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
```

The client is the left program and the server is the right one. The last line
proves that the request was really lost. Without it, the test would also pass
if `match` never found its packet.

## Connect the programs

- **The left program** sends to `127.0.0.1:leftPort()`, so take that address
  from the test. It can use any port and change it, but only one at a time. A
  reply goes to the port that sent last when the relay read the reply, even if
  a delay lets it leave later. A reply still on its way when the port changes
  can therefore reach the new port. If nothing had been sent, the reply fails.
- **The right program** binds a port on `127.0.0.1` and tells the test its
  number. If it restarts, it must bind the same port again.
- Each program sees every packet come from the relay, never from the other
  program's port.

`start()` takes the right program's port. Packets that arrive earlier wait in
the operating system's buffer. If both programs have fixed ports, pass the left
one first, as in `start(leftProgram, rightProgram)`. The relay then ignores any
other sender on the left and counts its packets as `unexpected`, and the right
program can speak first.

Both programs share the machine's network stack. For separate stacks, kernel
NAT, routing or firewall rules, use the
[Linux network harness](network_harness.md).

## Choose the faults

Pass one `UdpPolicy` for left to right and one for right to left.

| Field | Effect |
| --- | --- |
| `match` | Number only the packets for which this returns true, starting at 1. By default every packet has a number. |
| `drop` | Lose the packets with these numbers. |
| `delay` | Send every packet this long after the relay read it. |
| `hold` | Send `packet` after `behind` later numbered packets have left. After `limit` (default 1 s) without them, send it anyway. |
| `queueLimit` | Keep at most this many packets waiting, from 1 to 1024 (default 256). Lose new arrivals while the queue is full. |

Without `match`, retries and keepalives use up numbers too. A timer that fires
early can then move a fault to another packet, so number packets by arrival only
when the programs send a fixed sequence.

`match` runs on the relay's thread, so guard anything it shares with the test.
`stop()` waits for a call that is still running.

A packet is never sent early. How late it leaves depends on the machine, but
packets always leave in their scheduled order. With a `delay`, set `queueLimit`
above the number of packets that arrive during it: at 1000 packets per second,
300 ms needs more than 300.

A held packet keeps its place in the queue, so `queueLimit` must exceed the
number of holds. The constructor throws `std::invalid_argument` for that and
for other invalid policies, such as packet number 0 or a packet that is both
dropped and held.

### Deliver a request twice

To check that a server handles a repeated request once, hold the request until
the client's retry overtakes it. The server then receives both.

```cpp
gentest::UdpRelay relay({
    .match = [](std::string_view payload) { return payload == "request 3"; },
    .hold = {{.packet = 1, .behind = 1, .limit = std::chrono::seconds(10)}},
});
```

Check that `reordered` is 1, which proves that the retry came. Otherwise the
request counts in `holdsExpired` if the limit passed, or in `discarded` if the
relay stopped first.

## Check what happened

`stop()` returns the final status, and `status()` the current one from any
thread. `success()` is true if forwarding never stopped early and the relay
lost only the packets you chose to drop. It ignores packets that `stop()`
discards and `unexpected` ones. If you pass both ports to `start()`, also check
that `unexpected` is 0. Each direction has its own counters. A packet that a
program has received is already counted.

| Counter | Meaning |
| --- | --- |
| `received` | Packets the relay read from the program on that side |
| `forwarded` | Packets the operating system accepted for sending |
| `dropped` | Losses the policy asked for |
| `overflowed` | Losses because the queue was full |
| `sendFailed` | Packets that couldn't be sent, with the latest reason in `sendError` |
| `discarded` | Packets the relay had read but not sent when it stopped |
| `queued` | Packets waiting now |

Each received packet has exactly one of these outcomes, so `received` equals
the sum of the other six. Three more counters stand apart from that sum:
`reordered` and `holdsExpired` tell you whether each hold got its later packets
or reached its limit, and `unexpected` counts packets that were never numbered
or forwarded because `start()` excludes their sender.

Compare `received` with the number of packets your program sent. The operating
system can lose packets before the relay reads them, for example in a burst of
hundreds. The relay can't count those.

Later releases can add members to the end of these structs. Use member names
rather than positional initializers or structured bindings.

## Failures and shutdown

- **A program exits.** The relay keeps running, and packets for the closed port
  count as `forwarded`. Check the program's own
  [result](process.md#run-a-worker-and-check-its-result).
- **A send fails.** That packet counts as `sendFailed`. Forwarding continues.
- **Forwarding stops early.** If a receive fails, memory runs out or `match`
  throws, that packet and the waiting ones count as `discarded`, and the status
  holds the reason in `error`. For `match` it is `std::errc::operation_canceled`.
- **You call `stop()`.** Waiting packets are discarded, not sent, and both ports
  close. To let them arrive, first wait, with a deadline, until `received` matches
  the number your program sent and `queued` is 0. The destructor also stops the
  relay.

A relay starts once. Another `start()`, or one after `stop()`, throws
`std::logic_error`. Except for `status()`, use the relay from one thread.
