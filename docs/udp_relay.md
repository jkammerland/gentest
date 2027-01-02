# Testing over a lossy UDP link

Choose which UDP packets are lost, delayed or reordered on Linux, Windows or
macOS. Use `gentest::UdpRelay` for two programs or
[`gentest::UdpNetwork`](#connect-several-programs) for several peers and
links you can cut, restore or change as the test runs. Both forward packets
on `127.0.0.1`.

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

## Connect several programs

The [backup server example](../examples/14_udp_relay/cases.hpp) cuts replies
from the primary server. Requests still reach both servers. The client
receives the backup's reply and tries the primary again after recovery.

Each program binds its own loopback port and tells the test the number.
`addPeer()` returns a **proxy port**. Give the client the servers' proxy ports
and use those same ports to define the links. In CMake, request
`find_package(gentest CONFIG REQUIRED COMPONENTS UdpNetwork)` to check for
the multi-peer API. Link the same `gentest::udp_relay` target.

```cpp
// primaryPort, backupPort and clientPort are the programs' bound ports.
gentest::UdpNetwork net;
const auto primary = net.addPeer(primaryPort);
const auto backup  = net.addPeer(backupPort);
const auto client  = net.addPeer(clientPort);

for (const auto server : {primary, backup}) {
    net.addLink(client, server);
    net.addLink(server, client);
}
net.setBlocked(primary, client, true);
net.start();
```

A request to `primary` reaches the primary server with `client` as its source
port. The server can reply to the address it received. Each direction needs
its own link. Packets from an unknown sender or without a matching link count
towards `net.status().unexpected` and go no further.

Blocking drops packets queued on that link, including held packets and any
packet still being matched. Packets **read while blocked** are dropped
without calling `match` or advancing packet numbers. A packet still in the
operating system's buffer when you restore the link can get through. Wait
for the expected drops before restoring it.

```cpp
const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
ASSERT_TRUE(net.waitUntil(deadline, [&](const gentest::UdpNetworkStatus &status) {
    return status.link(primary, client).dropped == 1 &&
           status.link(backup, client).forwarded == 1;
}));
net.setBlocked(primary, client, false);
```

The example signals recovery over a separate `UdpRelay`. The client sends
a request there and waits for its echo. The test starts this relay only
after restoring the primary link.

### Partition a network

In the [five-process example](../examples/14_udp_relay/cases.hpp), A sends
two frames to B, which forwards them to C, D and E. Isolate C until D and E
have acknowledged the first frame. All three must receive the second.

```cpp
// b, c, d and e are the proxy ports of the corresponding programs.
net.setBlocked({{.from = b, .to = c}, {.from = c, .to = b}}, true);
net.start();

const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
ASSERT_TRUE(net.waitUntil(deadline, [&](const gentest::UdpNetworkStatus &status) {
    return status.link(b, c).dropped == 1 &&
           status.link(d, b).forwarded == 1 &&
           status.link(e, b).forwarded == 1;
}));
net.setBlocked({{.from = b, .to = c}, {.from = c, .to = b}}, false);
```

Pass every directed link that crosses the partition in one call. They change
together, even during forwarding. An unknown link leaves all links and queues
untouched. For a partition computed at runtime, pass a vector of
`gentest::UdpLink` values.

Only traffic sent to a proxy passes through it. Programs can still reach
each other's bound ports directly. For separate network stacks, kernel NAT,
routing or firewall rules, use the [Linux network harness](network_harness.md).

## Choose the faults

Pass a `UdpPolicy` for each direction to `UdpRelay`, or as the third argument
to `addLink()`. Each link has its own packet numbers and queue.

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
packets on a link leave in their scheduled order. With a `delay`, set `queueLimit`
above the number of packets that arrive during it: at 1000 packets per second,
300 ms needs more than 300.

A held packet keeps its place in the queue, so `queueLimit` must exceed the
number of holds. The `UdpRelay` constructor, `addLink()` and `setPolicy()` throw
`std::invalid_argument` for invalid policies, such as packet number 0 or a
packet that is both dropped and held.

### Change the policy after a handshake

```cpp
// The client has finished the handshake and is waiting to send its requests.
net.setPolicy(client, primary, {.drop = {1}, .delay = std::chrono::milliseconds(20)});
```

Let the client proceed after `setPolicy()` returns. The first request is lost
and the rest are delayed. To clear the faults, call
`net.setPolicy(client, primary, {})`.

Each change restarts numbering at 1 for packets the network reads from then
on. A packet already in `match` keeps its old rules. Counters accumulate and
queued packets keep their deadlines. A new numbered packet can release an old
hold once the original delay has elapsed. Lowering the queue limit keeps queued
packets and counts new arrivals as `overflowed` while the queue is full.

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
had no queue overflows or send failures. It ignores packets that `stop()`
discards and `unexpected` ones. If you pass both ports to `start()`, also check
that `unexpected` is 0. Each direction has its own counters. A packet that a
program has received is already counted.

For a network, `status.link(from, to)` returns one direction's counters.
`status.links` lists all links with their ports, blocked state and counters.
Check `status.unexpected` separately to catch a missing link.

Both APIs provide `waitUntil(deadline, predicate)`. It checks the current
status immediately, even at an expired deadline, then waits for changes.
The predicate runs on the calling thread without a relay lock. Use a condition
that stays true, such as `received >= 3`, since several changes can occur
between checks. A timeout, stop or forwarding error ends an unsatisfied wait
with `false`. Call `stop()` for final counts.

| Counter | Meaning |
| --- | --- |
| `received` | Packets the relay read from the program on that side |
| `forwarded` | Packets the operating system accepted for sending |
| `dropped` | Packets dropped by a policy or a blocked link |
| `overflowed` | Losses because the queue was full |
| `sendFailed` | Packets that couldn't be sent, with the latest reason in `sendError` |
| `discarded` | Packets the relay had read but not sent when it stopped |
| `queued` | Packets waiting now |

Each received packet has exactly one of these outcomes, so `received` equals
the sum of the other six. Three more counters stand apart from that sum:
`reordered` and `holdsExpired` tell you whether each hold got its later packets
or reached its limit, and `unexpected` counts packets that were never numbered
or forwarded because `UdpRelay::start()` excludes their sender.

Compare `received` with the number of packets your program sent. The operating
system can lose packets before the relay reads them, for example in a burst of
hundreds. The relay can't count those.

Later releases can add members to the end of these structs. Use member names
rather than positional initializers or structured bindings.

## Failures and shutdown

- **A program exits.** The relay keeps running, and packets for the closed port
  count as `forwarded`. Check the program's own
  [result](process.md#run-a-worker-and-check-its-result). A replacement on the
  same port can receive packets still queued for the old program. To discard
  them, block the incoming links before restarting and restore them when the
  replacement is ready.
- **A send fails.** That packet counts as `sendFailed`. Forwarding continues.
- **Forwarding stops early.** If a receive fails, memory runs out or `match`
  throws, that packet and the waiting ones count as `discarded`, and the status
  holds the reason in `error`. For `match` it is `std::errc::operation_canceled`.
- **You call `stop()`.** Waiting packets are discarded and the proxy ports
  close. To let them arrive, first wait, with a deadline, until `received` matches
  the number your program sent and `queued` is 0. The destructor also stops the
  relay.

Register distinct, nonzero program ports and connect distinct peers. Unknown
proxy ports, duplicate links and changes to a missing link throw
`std::invalid_argument`. Finish adding peers and at least one link before
starting a network.

A relay or network starts once. Starting an empty network, adding peers or
links after starting, starting twice or changing a stopped network throws
`std::logic_error`. Only `status()` and `waitUntil()` can also run on other
threads. Finish those calls before destroying the relay or network.
