#pragma once

#include "gentest/mock.h"
#include "types.hpp"

namespace fixture::mocks {
using AuthorizerMock = gentest::mock<fixture::Authorizer>;
using EmitterMock    = gentest::mock<fixture::Emitter>;
using BusMock        = gentest::mock<fixture::Bus>;
using SlotsMock      = gentest::mock<fixture::Slots>;
using LedgerMock     = gentest::mock<fixture::Ledger>;
using PrinterMock    = gentest::mock<fixture::Printer>;
using TallyMock      = gentest::mock<fixture::Tally>;
using SchedulerMock  = gentest::mock<fixture::Scheduler>;
using GridMock       = gentest::mock<fixture::Grid<fixture::Mode, 6>>;
using TopicMock      = gentest::mock<fixture::TextTopic>;
using ProbeMock      = gentest::mock<fixture::ValueProbe>;
} // namespace fixture::mocks
