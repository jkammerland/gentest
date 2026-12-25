#pragma once

#include "gentest/mock.h"
#include "types.hpp"

namespace fixture::mocks {
using StreamMock           = gentest::mock<fixture::IStream>;
using BothMock             = gentest::mock<fixture::IBoth>;
using InheritedServiceMock = gentest::mock<fixture::InheritedService>;
using CircleVisitorMock    = gentest::mock<fixture::CircleVisitor>;
using ReadWriterMock       = gentest::mock<fixture::ReadWriter>;
using FactoryMock          = gentest::mock<fixture::Factory>;
using LoggerMock           = gentest::mock<fixture::Logger>;
using FrontDoorMock        = gentest::mock<fixture::FrontDoor>;
using BellMock             = gentest::mock<fixture::Bell>;
using ValveMock            = gentest::mock<fixture::Valve>;
using SafeDoorMock         = gentest::mock<fixture::SafeDoor>;
using VaultDoorMock        = gentest::mock<fixture::VaultDoor>;
using FineDialMock         = gentest::mock<fixture::FineDial>;
} // namespace fixture::mocks
