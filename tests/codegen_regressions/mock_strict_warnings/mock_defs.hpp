#pragma once

#include "gentest/mock.h"
#include "types.hpp"

namespace fixture::mocks {
using FileStoreMock    = gentest::mock<fixture::FileStore>;
using JournalMock      = gentest::mock<fixture::Journal>;
using DeviceMock       = gentest::mock<fixture::Device>;
using DiskMock         = gentest::mock<fixture::Disk>;
using SubscriptionMock = gentest::mock<fixture::Subscription>;
} // namespace fixture::mocks
