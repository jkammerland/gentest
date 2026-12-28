#pragma once
#include "gentest/attributes.h"
#include "gentest/harness.h"

namespace harness_tests {
[[gentest::test("harness/ipc/queue")]] void                    queue();
[[gentest::test("harness/ipc/moved_channel")]] void            movedChannel();
[[gentest::test("harness/ipc/process")]] void                  process();
[[gentest::test("harness/ipc/owner_death")]] void              channelOwnerDeath();
[[gentest::test("harness/ipc/channel_failures")]] void         channelFailures();
[[gentest::test("harness/ipc/process_signal")]] void           processSignal();
[[gentest::test("harness/session/runner_death")]] void         runnerDeath();
[[gentest::test("harness/session/composition")]] auto          composition() -> gentest::awaitable<>;
[[gentest::test("harness/session/signals")]] auto              signals() -> gentest::awaitable<>;
[[gentest::test("harness/session/signal_cancellation")]] auto  signalCancellation() -> gentest::awaitable<>;
[[gentest::test("harness/session/failures")]] auto             failures() -> gentest::awaitable<>;
[[gentest::test("harness/session/orphans")]] auto              orphans() -> gentest::awaitable<>;
[[gentest::test("harness/session/control_backpressure")]] auto controlBackpressure() -> gentest::awaitable<>;
[[gentest::test("harness/session/invalid_specs")]] auto        invalidSpecs() -> gentest::awaitable<>;
[[gentest::test("harness/session/invalid_commands")]] auto     invalidCommands() -> gentest::awaitable<>;
[[gentest::test("harness/session/environment")]] auto          environment() -> gentest::awaitable<>;
[[gentest::test("harness/session/overlapping_stops")]] auto    overlappingStops() -> gentest::awaitable<>;
[[gentest::test("harness/session/moved_session")]] auto        movedSession() -> gentest::awaitable<>;
[[gentest::test("harness/session/startup")]] auto              startup() -> gentest::awaitable<>;
[[gentest::test("harness/session/descriptor_limits")]] auto    descriptorLimits() -> gentest::awaitable<>;
[[gentest::test("harness/session/cleanup")]] auto              cleanup() -> gentest::awaitable<>;
[[gentest::test("harness/network/stateful_nat")]] auto         statefulNat() -> gentest::awaitable<>;
[[gentest::test("harness/network/netem_delay")]] auto          netemDelay() -> gentest::awaitable<>;
[[gentest::test("harness/network/forwarding")]] auto           forwarding() -> gentest::awaitable<>;
[[gentest::test("harness/network/ipv6_forwarding")]] auto      ipv6Forwarding() -> gentest::awaitable<>;
[[gentest::test("harness/network/forwarding_failure")]] auto   forwardingFailure() -> gentest::awaitable<>;
} // namespace harness_tests
