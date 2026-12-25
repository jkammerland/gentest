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
using UnnamedMock    = gentest::mock<fixture::Unnamed>;
using SignalMock     = gentest::mock<fixture::Signal<int, char>>;
using MeterMock      = gentest::mock<fixture::Meter>;
using LimitedMock    = gentest::mock<fixture::Limited<int>>;
using DefaultsMock   = gentest::mock<fixture::Defaults>;
using CalculatorMock = gentest::mock<fixture::Calculator>;
using ConverterMock  = gentest::mock<fixture::Converter>;
using PoolMock       = gentest::mock<fixture::Pool<int>>;
using EntryMock      = gentest::mock<fixture::Pool<long>::Entry>;
using SessionMock    = gentest::mock<fixture::Session>;
using ClientMock     = gentest::mock<fixture::Client>;
using PlainMock      = gentest::mock<fixture::PlainClient>;
using ShadowMock     = gentest::mock<fixture::Shadow>;
using TopicMock      = gentest::mock<fixture::TextTopic>;
using ProbeMock      = gentest::mock<fixture::ValueProbe>;
} // namespace fixture::mocks
