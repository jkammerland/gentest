#pragma once
#include "gentest/record_cbor.h"
#include "gentest/runner.h"
#include "gentest/team.h"

#include <cbor_tags/cbor_decoder.h>
#include <vector>

struct Snapshot {
    std::string      device;
    std::vector<int> samples;
    bool             operator==(const Snapshot &) const = default;
};
inline int encoded = 0;
struct BadCbor {
    template <class Encoder> auto encode(Encoder &) const -> typename Encoder::expected_type {
        ++encoded;
        return cbor::tags::unexpected<cbor::tags::status_code>(cbor::tags::status_code::error);
    }
};
struct Tagged {
    std::vector<std::byte>        bytes;
    template <class Encoder> auto encode(Encoder &encoder) const { return encoder(cbor::tags::static_tag<60000>{}, bytes); }
};
namespace adapter {
struct Measured : gentest::FixtureSetup, gentest::FixtureTearDown {
    void setUp() override { encoded = 0; }
    void tearDown() override { gentest::record_property("encoded", encoded); }
};
[[gentest::test]] inline void success() {
    Snapshot value{"simulator", {1, 2, 3}};
    gentest::record_cbor("snapshot", value, {.schema = "snapshot/v1"});
    std::vector<std::byte> bytes;
    auto                   encoder = cbor::tags::make_encoder(bytes);
    gentest::require(encoder(value).has_value());
    Snapshot decoded;
    auto     decoder = cbor::tags::make_decoder(bytes);
    gentest::require(decoder(decoded).has_value());
    gentest::expect(decoded == value);
    value.device = "mutated";
    gentest::record_cbor("empty", std::vector<int>{});
    gentest::record_cbor("tagged", Tagged{{std::byte{0}, std::byte{255}}});
}

// The runtime encodes what a team sends with a cbor_tags of its own, so this program has two of them.
inline void encodes(gentest::Channel<Snapshot> snapshots, gentest::Event<std::vector<std::byte>> encoded_snapshot) {
    const auto             value = snapshots.receive();
    std::vector<std::byte> bytes;
    auto                   encoder = cbor::tags::make_encoder(bytes);
    gentest::require(value.has_value() && encoder(*value).has_value());
    encoded_snapshot.set(bytes);
}
inline void decodes(gentest::Channel<Snapshot> snapshots, gentest::Event<std::vector<std::byte>> encoded_snapshot) {
    const Snapshot value{"simulator", {1, 2, 3}};
    snapshots.send(value);
    snapshots.close();

    const auto bytes = encoded_snapshot.wait();
    Snapshot   decoded;
    auto       decoder = cbor::tags::make_decoder(bytes);
    gentest::require(decoder(decoded).has_value());
    gentest::expect(decoded == value);
}
[[gentest::test]] inline void team() {
    gentest::Team processes;
    auto          snapshots        = processes.channel<Snapshot>("snapshots");
    auto          encoded_snapshot = processes.event<std::vector<std::byte>>("encoded");
    processes.add<encodes>(snapshots, encoded_snapshot);
    processes.add<decodes>(snapshots, encoded_snapshot);
    gentest::expect(processes.run());
    gentest::record_cbor("snapshot", Snapshot{"simulator", {1, 2, 3}});
}

[[gentest::test]] inline void errors() {
    gentest::record_cbor("before", 42);
    gentest::record_cbor("bad", BadCbor{});
    gentest::record_cbor("after", 43);
}
[[gentest::bench("timed")]] inline void timed(Measured &) { gentest::record_cbor("forbidden", BadCbor{}); }
} // namespace adapter
