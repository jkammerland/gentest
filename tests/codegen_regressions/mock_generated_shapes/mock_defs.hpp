#pragma once

#include "gentest/mock.h"
#include "types.hpp"

namespace fixture::mocks {
using AuthorizerMock      = gentest::mock<fixture::Authorizer>;
using EmitterMock         = gentest::mock<fixture::Emitter>;
using BusMock             = gentest::mock<fixture::Bus>;
using SlotsMock           = gentest::mock<fixture::Slots>;
using LedgerMock          = gentest::mock<fixture::Ledger>;
using UnnamedMock         = gentest::mock<fixture::Unnamed>;
using SignalMock          = gentest::mock<fixture::Signal<int, char>>;
using PoolMock            = gentest::mock<fixture::Pool<int>>;
using EntryMock           = gentest::mock<fixture::Pool<long>::Entry>;
using ShadowMock          = gentest::mock<fixture::Shadow>;
using DerivedDefaultsMock = gentest::mock<fixture::DerivedDefaults>;
using LockedMock          = gentest::mock<fixture::Locked>;
using IdleMock            = gentest::mock<fixture::Idle>;
using DiamondMock         = gentest::mock<fixture::Diamond>;
} // namespace fixture::mocks
