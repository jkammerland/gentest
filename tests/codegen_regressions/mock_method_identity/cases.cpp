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

void hidden_overloads() {
    gentest::mock<Overloads> overloaded;
    using Read = int (Overloads::*)(int);
    gentest::expect<static_cast<Read>(&Overloads::read)>(overloaded, "read").returns(10);
    gentest::expect<static_cast<Read>(&Overloads::read<int>)>(overloaded, "read<int>").returns(11);
#if !defined(_MSC_VER)
    // Selecting a pointer at runtime must not require a definition of unused(int).
    gentest::expect(overloaded, static_cast<Read>(&Overloads::read)).returns(12);
    gentest::expect(overloaded, static_cast<Read>(&Overloads::read<int>)).returns(13);
#endif

    // Both constants name the same virtual method, even after dropping
    // noexcept. The same-signature unused() has no definition.
    EXPECT_CALL(overloaded, value).returns(18);
    gentest::expect<static_cast<int (Overloads::*)()>(&Overloads::value)>(overloaded, "value").returns(19);

    gentest::expect_eq(overloaded.read(3), 10, "ordinary overload without linking unused(int)");
    gentest::expect_eq(overloaded.read<int>(3), 11, "template overload with the same signature");

#if !defined(_MSC_VER)
    gentest::expect_eq(overloaded.read<int>(3), 13, "runtime template pointer");
    gentest::expect_eq(overloaded.read(3), 12, "runtime ordinary pointer");
#endif

    gentest::expect_eq(overloaded.value(), 18, "macro-selected virtual method");
    gentest::expect_eq(overloaded.value(), 19, "explicit virtual method without noexcept");

    gentest::mock<NonAssignable> non_assignable;
    EXPECT_CALL(non_assignable, read).returns(16);
    gentest::expect_eq(non_assignable.read(), 16, "selector on a class with deleted assignment");

    gentest::mock<Buffer> buffer;
    EXPECT_CALL(buffer, read).returns(14);
#if defined(_MSC_VER)
    // The MSVC ABI cannot distinguish the runtime pointer from size<int>.
    gentest::expect<&Buffer::read>(buffer, "read").returns(15);
#else
    gentest::expect(buffer, static_cast<int (Buffer::*)(int)>(&Buffer::read)).returns(15);
#endif

    // An ordinary static method must not instantiate length<int> or count<int>.
    EXPECT_CALL(buffer, capacity).with(3).returns(17);

    gentest::expect_eq(buffer.read(1), 14, "constant ordinary pointer");
    gentest::expect_eq(buffer.read(2), 15, "explicit ordinary pointer");
    gentest::expect_eq(buffer.capacity(3), 17, "ordinary method beside unrelated static templates");

    gentest::mock<Holder::Api> api;
    EXPECT_CALL(api, get).returns(13);
    gentest::expect_eq(api.get(), 13, "private declaring class");

    gentest::mock<PartiallyOverridden> mock;
    gentest::expect(mock, static_cast<long (InheritedBase::*)(long)>(&InheritedBase::inherited)).returns(31);
    EXPECT_CALL(mock, inherited).returns(32);

    InheritedBase &base = mock;
    gentest::expect_eq(base.inherited(1L), 31, "hidden base overload");
    gentest::expect_eq(base.inherited(1), 32, "overridden overload");
}

void shared_overrides() {
    gentest::mock<Service> mock;
    gentest::expect(mock, &Left::read).returns(1);
    gentest::expect<&Right::read>(mock, "read").returns(2);
    gentest::expect(mock, &Left::close).returns(3);
    gentest::expect<&Right::close>(mock, "close").returns(4);
    gentest::expect(mock, &Left::open).returns(5);
    EXPECT_CALL(mock, open<int>).returns(6);
    EXPECT_CALL(mock, scale<int>).returns(7);

    Left  &left  = mock;
    Right &right = mock;
    static_assert(noexcept(mock.close()));
    gentest::expect_eq(left.read(0), 1, "overload from first base");
    gentest::expect_eq(right.read(0), 2, "overload from second base");
    gentest::expect_eq(left.close(), 3, "one override for both bases");
    gentest::expect_eq(right.close(), 4, "noexcept base");
    gentest::expect_eq(left.open(), 5, "overridden base pointer");
    gentest::expect_eq(mock.open(0), 6, "member template beside a final method");
    gentest::expect_eq(mock.scale(0), 7, "static template");
}

void inherited_non_virtual_death() {
    gentest::mock<Service> mock;
    EXPECT_CALL(mock, knock).times(0);
    (void)mock.knock(1);
}

void cast_base_death() {
    gentest::mock<Service> mock;
    gentest::expect(mock, static_cast<int (Service::*)(int)>(&Left::knock)).times(0);
    (void)mock.knock(1);
}

void unique_cast_base_death() {
    gentest::mock<Service> mock;
    gentest::expect(mock, static_cast<int (Service::*)() const>(&Left::inspect)).times(0);
}

void constant_final_method_death() {
    gentest::mock<Service> mock;
    gentest::expect<&Service::fixed>(mock, "fixed").times(0);
}

void noexcept_collision_death() {
    gentest::mock<Overloads> mock;
    gentest::make_nice(mock);
    gentest::expect(mock, &Overloads::value).times(0);
    (void)mock.value();
}

void null_member_death() {
    gentest::mock<Overloads> mock;
    gentest::expect(mock, static_cast<int (Overloads::*)(int)>(nullptr)).times(0);
}

void assignment_death() {
    using Assign = Overloads &(Overloads::*)(const Overloads &);
    gentest::mock<Overloads> mock;
    gentest::expect(mock, static_cast<Assign>(&Overloads::operator=)).times(0);
}

void noexcept_template_death() {
    gentest::mock<Service> mock;
    gentest::make_nice(mock);
    // A distinct argument type isolates the noexcept conversion from Left::read(int).
    gentest::expect(mock, static_cast<int (Service::*)(short)>(&Service::open<short>)).times(0);
    (void)mock.open<short>(1);
}

void final_method_death() {
    gentest::mock<Service> mock;
    gentest::make_nice(mock);
    gentest::expect(mock, &Service::fixed).times(0);
    (void)mock.fixed(1);
}

int unrelated(int value) { return value; }

void runtime_foreign_static_death() {
    gentest::mock<Overloads> mock;
    gentest::expect(mock, &unrelated).times(0);
}

void foreign_static_death() {
    gentest::mock<Service> mock;
    gentest::expect<&unrelated>(mock, "unrelated").times(0);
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
