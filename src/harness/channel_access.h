#pragma once

#include "gentest/harness_client.h"

#include <array>

namespace gentest::harness::detail {
// Both ends of a channel share a memory descriptor and one eventfd per direction.
using ChannelDescriptors = std::array<int, 3>;
enum class ChannelSide : unsigned { session, program };

struct ChannelAccess {
    static auto create() -> Channel;
    static auto attach(ChannelDescriptors descriptors, ChannelSide side = ChannelSide::program) -> Channel;
    static auto descriptors(const Channel &channel) -> ChannelDescriptors;
};
} // namespace gentest::harness::detail
