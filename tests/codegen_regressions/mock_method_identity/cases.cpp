#include "cases.hpp"

#include "gentest/assertions.h"
#include "gentest/runner.h"
#include "public/mock_method_identity_mocks.hpp"

namespace fixture {

void multiple_inheritance_signatures() {
    gentest::mock<IStream> mock_stream;
    int                    written = 0;
    EXPECT_CALL(mock_stream, write).times(1).with(7).invokes([&](int value) { written = value; });
    EXPECT_CALL(mock_stream, read).times(2).returns(42);

    IStream &stream = mock_stream;
    gentest::expect_eq(stream.read(), 42, "read() takes its own expectation");
    stream.write(7);
    gentest::expect_eq(stream.read(), 42, "read() is not consumed by write()");
    gentest::expect_eq(written, 7, "write() takes its own expectation");
}

void multiple_inheritance_same_signature() {
    gentest::mock<IBoth> mock_both;
    EXPECT_CALL(mock_both, left).times(1).returns(1);
    gentest::expect(mock_both, &IBoth::right).times(1).returns(2);

    IBoth &both = mock_both;
    gentest::expect_eq(both.right(), 2, "right() result");
    gentest::expect_eq(both.left(), 1, "left() result");
}

void inherited_methods() {
    gentest::mock<InheritedService> mock_service;
    EXPECT_CALL(mock_service, visible).times(1).returns(10);
    EXPECT_CALL(mock_service, plain).times(1).returns(20);
    gentest::expect(mock_service, static_cast<int (InheritedBase::*)(int)>(&InheritedService::inherited)).times(1).returns(30);
    gentest::expect(mock_service, static_cast<long (InheritedService::*)(long)>(&InheritedService::inherited)).times(1).returns(40L);

    InheritedBase &base = mock_service;
    gentest::expect_eq(mock_service.visible(1), 10, "own method");
    gentest::expect_eq(base.plain(1), 20, "inherited const noexcept method");
    gentest::expect_eq(base.inherited(1), 30, "inherited overload selected by its declaring class");
    gentest::expect_eq(base.inherited(1L), 40L, "inherited overload selected through the target class");
}

void hidden_base_overloads() {
    gentest::mock<CircleVisitor> mock_visitor;
    gentest::expect(mock_visitor, static_cast<int (Visitor::*)(const Square &)>(&Visitor::visit)).times(1).returns(20);
    gentest::expect(mock_visitor, static_cast<int (CircleVisitor::*)(const Circle &)>(&CircleVisitor::visit)).times(1).returns(30);

    Visitor &visitor = mock_visitor;
    gentest::expect_eq(visitor.visit(Square{}), 20, "overload that the target hides");
    gentest::expect_eq(visitor.visit(Circle{}), 30, "overload that the target overrides");

    gentest::mock<CircleVisitor> mock_nice;
    gentest::make_nice(mock_nice);
    gentest::expect_eq(static_cast<Visitor &>(mock_nice).run_hook(5), 0, "hidden protected overload is intercepted");
}

void same_method_in_two_bases() {
    gentest::mock<ReadWriter> mock_stream;
    int                       closed = 0;
    EXPECT_CALL(mock_stream, close).times(2).invokes([&] { ++closed; });
    EXPECT_CALL(mock_stream, size).times(1).returns(3);
    gentest::expect(mock_stream, &Reader::seek).times(1).with(4).returns(5);
    gentest::expect<&Writer::seek>(mock_stream, "Writer::seek").times(1).with(6L).returns(7);

    Reader &reader = mock_stream;
    Writer &writer = mock_stream;
    static_assert(noexcept(mock_stream.close()), "the override has the strictest exception specification of both bases");
    reader.close();
    writer.close();
    gentest::expect_eq(closed, 2, "one override serves both bases");
    gentest::expect_eq(reader.size(), 3, "method of one base");
    gentest::expect_eq(reader.seek(4), 5, "overload of the first base");
    gentest::expect_eq(writer.seek(6L), 7, "overload of the second base");

    gentest::mock<ReadWriter> mock_by_base;
    gentest::expect(mock_by_base, &Reader::close).times(1);
    gentest::expect<&Writer::close>(mock_by_base, "Writer::close").times(1);
    static_cast<Reader &>(mock_by_base).close();
    static_cast<Writer &>(mock_by_base).close();
}

void covariant_methods_in_two_bases() {
    gentest::mock<Factory> mock_factory;
    Polygon                triangle;
    triangle.sides = 3;
    EXPECT_CALL(mock_factory, make).times(1).with(3).returns(&triangle);
    gentest::expect<&ShapeFactory::make>(mock_factory, "ShapeFactory::make").times(1).with(3).returns(&triangle);

    const ShapeFactory   &shapes   = mock_factory;
    const PolygonFactory &polygons = mock_factory;
    gentest::expect(shapes.make(3) == &triangle, "call through the base that returns the base class");
    gentest::expect(polygons.make(3) == &triangle, "call through the base that returns the derived class");
}

void member_template_overload() {
    gentest::mock<Logger> mock_logger;
    gentest::expect(mock_logger, static_cast<int (Logger::*)(const char *)>(&Logger::log)).times(1).with("text").returns(1);
    gentest::expect<&Logger::log<int>>(mock_logger, "Logger::log<int>").times(1).with(5).returns(2);
    gentest::expect<static_cast<int (Logger::*)() const>(&Logger::level)>(mock_logger, "Logger::level").times(1).returns(3);
    gentest::expect<static_cast<int (Logger::*)() const>(&Logger::level<int>)>(mock_logger, "Logger::level<int>").times(1).returns(4);

    const char *text   = "text";
    Logger     &logger = mock_logger;
    gentest::expect_eq(logger.log(text), 1, "virtual method");
    gentest::expect_eq(mock_logger.log(5), 2, "member template");
    gentest::expect_eq(logger.level(), 3, "virtual method with the type of a member template");
    gentest::expect_eq(mock_logger.level<int>(), 4, "member template with the type of a virtual method");
}

void base_pointer_names_override() {
    gentest::mock<FrontDoor> mock_door;
    gentest::expect(mock_door, &Door::open).times(1).returns(10);
    gentest::expect<&Door::open>(mock_door, "Door::open").times(1).returns(11);
    EXPECT_CALL(mock_door, lock<int>).times(1).returns(12);
    EXPECT_CALL(mock_door, lock<int &>).times(1).returns(13);

    Door &door  = mock_door;
    int   value = 0;
    gentest::expect_eq(door.open(), 10, "pointer to the overridden base method");
    gentest::expect_eq(door.open(), 11, "constant pointer to the overridden base method");
    gentest::expect_eq(mock_door.lock<int>(1), 12, "member template next to a final method");
    gentest::expect_eq(mock_door.lock<int &>(value), 13, "member template instantiated with a reference");
    gentest::expect_eq(door.close(), 2, "final method runs the original");
    gentest::expect_eq(mock_door.knock(), 7, "inherited non-virtual method runs the original");

    gentest::mock<Bell> mock_bell;
    EXPECT_CALL(mock_bell, ring).times(1).with(1).returns(14);
    gentest::expect_eq(mock_bell.ring(), 14, "static method with a default argument");
}

void cast_without_noexcept() {
    gentest::mock<Valve> mock_valve;
    gentest::expect<static_cast<int (Valve::*)(int) const>(&Valve::turn)>(mock_valve, "Valve::turn").times(1).with(1).returns(10);
    gentest::expect<static_cast<int (Valve::*)(long)>(&Valve::flush)>(mock_valve, "Valve::flush").times(1).with(2L).returns(20);
    gentest::expect<static_cast<int (*)(int)>(&Valve::limit)>(mock_valve, "Valve::limit").times(1).with(3).returns(30);

    const Valve &valve = mock_valve;
    gentest::expect_eq(valve.turn(1), 10, "virtual method");
    gentest::expect_eq(mock_valve.flush(2L), 20, "non-virtual method");
    gentest::expect_eq(mock_valve.limit(3), 30, "static method");
}

void restricted_bases() {
    gentest::mock<SafeDoor> mock_safe;
    EXPECT_CALL(mock_safe, open).times(1).returns(1);
    EXPECT_CALL(mock_safe, trigger).times(1).returns(2);
    EXPECT_CALL(mock_safe, silence).times(1).returns(3);
    gentest::expect_eq(mock_safe.open(), 1, "public method");
    gentest::expect_eq(alarm_of(mock_safe).trigger(), 2, "pure virtual method of a protected base");
    gentest::expect_eq(alarm_of(mock_safe).silence(), 3, "virtual method of a protected base");

    gentest::mock<VaultDoor> mock_vault;
    EXPECT_CALL(mock_vault, open).times(1).returns(4);
    gentest::expect(mock_vault, &Alarm::trigger).times(1).returns(6);
    EXPECT_CALL(mock_vault, silence).times(1).returns(7);
    EXPECT_CALL(mock_vault, check).times(1).with(1).returns(8);
    gentest::expect(mock_vault, &Keypad::operator()).times(1).with(2).returns(9);
    gentest::expect_eq(mock_vault.open(), 4, "public method");
    gentest::expect_eq(alarm_of(mock_vault).trigger(), 6, "pure virtual method of a private base");
    gentest::expect_eq(alarm_of(mock_vault).silence(), 7, "virtual method of a private base");
    gentest::expect_eq(keypad_of(mock_vault).enter(1), 8, "protected method of a private base");
    gentest::expect_eq(keypad_of(mock_vault)(2), 9, "operator of a private base");
}

void using_declared_overload() {
    gentest::mock<FineDial> mock_dial;
    gentest::expect(mock_dial, static_cast<int (FineDial::*)(double)>(&FineDial::turn)).times(1).with(1.5).returns(8);
    gentest::expect_eq(mock_dial.turn(1.5), 8, "overload of the target");
    gentest::expect_eq(mock_dial.turn(7), 7, "overload from the using-declaration runs the original");
}

// The mock does not intercept these methods, so an expectation on one of them
// would pass or fail without looking at any call.
void inherited_non_virtual_death() {
    gentest::mock<FrontDoor> mock_door;
    gentest::expect(mock_door, &FrontDoor::knock).times(0);
    (void)mock_door.knock();
}

void final_method_death() {
    gentest::mock<FrontDoor> mock_door;
    gentest::expect(mock_door, &FrontDoor::close).times(0);
    (void)mock_door.close();
}

void covariant_base_pointer_death() {
    gentest::mock<Factory> mock_factory;
    gentest::expect(mock_factory, &PolygonFactory::make).times(0);
    gentest::expect(mock_factory, &ShapeFactory::make).times(0);
}

// An expectation stored under an identity that a differently typed call also
// reaches must be rejected, never reinterpreted.
void foreign_signature_death() {
    using gentest::detail::mocking::InstanceState;
    using gentest::detail::mocking::MethodIdentity;

    InstanceState state;
    const auto    id = MethodIdentity::from(&IWriter::write);
    (void)state.push_expectation<void, int>(id, "::fixture::IWriter::write");
    gentest::expect_eq(state.dispatch<int>(id, "::fixture::IReader::read"), 0, "a rejected call returns a default value");
}

} // namespace fixture
