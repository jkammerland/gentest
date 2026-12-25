#include "cases.hpp"

#include "gentest/assertions.h"
#include "gentest/runner.h"
#include "public/mock_generated_shapes_mocks.hpp"

#include <array>
#include <cstdarg>
#include <memory>
#include <string>

namespace fixture {

void parameter_names() {
    gentest::mock<Authorizer> mock_auth;
    EXPECT_CALL(mock_auth, authorize).times(1).with("secret").returns(true);
    EXPECT_CALL(mock_auth, refresh).times(1).with("old", "new").returns(true);
    EXPECT_CALL(mock_auth, internals).times(1).with(1, 2, 3, 4).returns(10);

    const Authorizer &auth = mock_auth;
    gentest::expect(mock_auth.authorize("secret"), "authorize(token)");
    gentest::expect(mock_auth.refresh("old", "new"), "refresh(token, fallback_token)");
    gentest::expect_eq(auth.internals(1, 2, 3, 4), 10, "parameters named like generated members");
}

void parameter_packs() {
    gentest::mock<Emitter> mock_emitter(1, 2.0, "three");
    int                    emitted = 0;
    gentest::expect<&Emitter::emit<int, std::string>>(mock_emitter, "::fixture::Emitter::emit<int, std::string>")
        .times(1)
        .invokes([&](int &&number, std::string &&text) { emitted = number + static_cast<int>(text.size()); });
    gentest::expect<&Emitter::count<long, char>>(mock_emitter, "::fixture::Emitter::count<long, char>")
        .times(1)
        .with(5, 6L, 'x')
        .returns(7);

    mock_emitter.emit(4, std::string("abc"));
    gentest::expect_eq(emitted, 7, "pack arguments are forwarded");
    gentest::expect_eq(mock_emitter.count(5, 6L, 'x'), 7, "by-value pack arguments are forwarded");
}

void operator_templates() {
    gentest::mock<Bus> mock_bus;
    Bus                bus;
    int                shifted = 0;
    EXPECT_CALL(mock_bus, operator<< <int>).times(1).invokes([&](const int &value) -> Bus & {
        shifted = value;
        return bus;
    });
    EXPECT_CALL(mock_bus, operator< <int>).times(1).with(3).returns(true);

    // A protected operator template must retain its selected specialization.
    EXPECT_CALL(mock_bus, operator[]<int>).with(7).returns(12);
    EXPECT_CALL(mock_bus, operator[]<long>).with(7L).returns(18L);
    gentest::expect_eq(mock_bus[7L], 18L);
    gentest::expect_eq(mock_bus[7], 12);

    mock_bus << 9;
    gentest::expect_eq(shifted, 9, "operator<< <int> dispatches");
    gentest::expect(mock_bus < 3, "operator< <int> dispatches");
}

void qualified_expressions() {
    gentest::mock<Slots> mock_slots;
    int                  sum = 0;
    EXPECT_CALL(mock_slots, fill<int>).times(1).invokes([&](const std::array<int, 3> &values) {
        for (const int value : values)
            sum += value;
    });
    EXPECT_CALL(mock_slots, grow<int>).times(1).invokes([&](const std::array<int, 4> &values) { sum += values[3]; });
#if !defined(_MSC_VER)
    EXPECT_CALL(mock_slots, call<int>).times(1).invokes([&](void (*callback)(int) noexcept, int value) {
        callback(value);
        sum += value;
    });
#endif

    mock_slots.fill(std::array<int, 3>{1, 2, 3});
    mock_slots.grow(std::array<int, 4>{0, 0, 0, 10});
    gentest::expect_eq(sum, 16, "expressions in member template signatures resolve inside namespace gentest");
#if !defined(_MSC_VER)
    mock_slots.call<int>([](int) noexcept {}, 100);
    gentest::expect_eq(sum, 116, "dependent noexcept-specifiers resolve inside namespace gentest");
#endif
}

namespace {

// NOLINTNEXTLINE(cert-dcl50-cpp,modernize-avoid-variadic-functions): makes a va_list
int call_print(Printer &printer, const char *format, ...) {
    va_list args;
    va_start(args, format);
    const int result = printer.print(format, args) + printer.resume(args);
    va_end(args);
    return result;
}

// NOLINTNEXTLINE(cert-dcl50-cpp,modernize-avoid-variadic-functions): makes a va_list
int call_non_virtual(gentest::mock<Printer> &printer, gentest::mock<Tally> &tally, int number, ...) {
    va_list args;
    va_start(args, number);
    int       out    = 0;
    const int result = tally.count(number, args) + printer.scan(&out, args);
    va_end(args);
    return result;
}

} // namespace

void va_list_parameters() {
    gentest::mock<Printer> mock_printer;
    gentest::mock<Tally>   mock_tally;
    EXPECT_CALL(mock_printer, print).times(1).invokes([](const char *, va_list args) { return va_arg(args, int); });
    EXPECT_CALL(mock_printer, resume).times(1).invokes([](va_list &) { return 100; });
    EXPECT_CALL(mock_printer, set_sink).times(1);
    EXPECT_CALL(mock_tally, count).times(1).invokes([](int number, va_list args) { return number + va_arg(args, int); });
    EXPECT_CALL(mock_printer, scan<int>).times(1).invokes([](int *, va_list) { return 1000; });

    gentest::expect_eq(call_print(mock_printer, "%d", 7), 107, "virtual methods receive the argument list");
    gentest::expect_eq(call_non_virtual(mock_printer, mock_tally, 5, 6), 1011, "non-virtual methods receive the argument list");
    static_cast<Printer &>(mock_printer).set_sink(nullptr);
}

void default_arguments() {
    gentest::mock<Scheduler> mock_scheduler(2);
    gentest::expect_eq(mock_scheduler.mode, Mode::Slow, "constructor");

    EXPECT_CALL(mock_scheduler, names).times(1).with(Mode::Slow, 2, 20).returns(1);
    EXPECT_CALL(mock_scheduler, types)
        .times(1)
        .with(Mode::Slow, Mode::Slow, Mode::Slow, static_cast<int>(sizeof(Options)), nullptr, std::vector<Mode>{Mode::Fast, Mode::Slow},
              std::vector<int>{})
        .returns(2);
    EXPECT_CALL(mock_scheduler, macros).times(1).with(4, Mode::Slow).returns(3);
    EXPECT_CALL(mock_scheduler, literals).times(1).with(5ms, 5ms, "a\"b").returns(4);
    EXPECT_CALL(mock_scheduler, restricted).times(1).with(3, 4, 1).returns(5);
    gentest::expect_eq(mock_scheduler.names(), 1, "qualified names");
    gentest::expect_eq(mock_scheduler.types(), 2, "types");
    gentest::expect_eq(mock_scheduler.macros(), 3, "macros");
    gentest::expect_eq(mock_scheduler.literals(), 4, "user-defined literals");
    gentest::expect_eq(mock_scheduler.restricted(), 5, "private and protected constants");

    gentest::mock<Grid<Mode, 6>> mock_grid;
    EXPECT_CALL(mock_grid, cells).times(1).with(Mode::Fast, 6, 6 * static_cast<int>(sizeof(Mode))).returns(6);
    EXPECT_CALL(mock_grid, visit<int>).times(1).with(1, 2, 3).returns(7);
    gentest::expect_eq(mock_grid.cells(), 6, "class template");
    gentest::expect_eq(mock_grid.visit<int>(1), 7, "member template of a class template");
}

void top_level_parameter_qualifiers() {
    gentest::mock<Ledger> mock_ledger("cash", 5);
    gentest::expect_eq(mock_ledger.account, "cash", "const constructor argument");
    gentest::expect_eq(mock_ledger.balance, 5, "constructor argument whose alias is const");

    char buffer = 'a';
    EXPECT_CALL(mock_ledger, post).times(1).with(3, "rent", &buffer).returns(4);
    EXPECT_CALL(mock_ledger, adopt).times(1).invokes([](std::unique_ptr<int> entry, void (*)(int), int id) { return *entry + id; });
    gentest::mock<Tally> mock_tally;
    EXPECT_CALL(mock_tally, add).times(1).with(6).returns(7);
    EXPECT_CALL(mock_ledger, record<int>).times(1).with(8, nullptr).returns(9);

    Ledger &ledger = mock_ledger;
    gentest::expect_eq(ledger.post(3, "rent", &buffer), 4, "virtual method");
    gentest::expect_eq(ledger.adopt(std::make_unique<int>(40), nullptr, 2), 42, "const move-only argument is handed to the action");
    gentest::expect_eq(mock_tally.add(6), 7, "non-virtual method");
    gentest::expect_eq(mock_ledger.record<int>(8, nullptr), 9, "member template");

#if defined(__clang__)
    // GCC rejects the address of a member template with a const parameter pack.
    gentest::mock<Ledger> mock_pack("cash", 5);
    int                   count = 0;
    gentest::expect<&Ledger::record_all<int, long>>(mock_pack, "::fixture::Ledger::record_all<int, long>")
        .times(1)
        .invokes([&](int first, long second) { count = first + static_cast<int>(second); });
    mock_pack.record_all(1, 2L);
    gentest::expect_eq(count, 3, "const parameter pack");
#endif
}

void unnamed_parameters() {
    gentest::mock<Unnamed> mock_unnamed;
    EXPECT_CALL(mock_unnamed, swap).times(1).with(1, 2).returns(3);
    EXPECT_CALL(mock_unnamed, shift).times(1).with(1, 2, 3).returns(4);
    gentest::expect_eq(mock_unnamed.swap(1, 2), 3, "unnamed parameter after a parameter named arg1");
    gentest::expect_eq(mock_unnamed.shift(1, 2, 3), 4, "unnamed parameter before a parameter named arg0");

    gentest::mock<Signal<int, char>> mock_signal;
    EXPECT_CALL(mock_signal, emit).times(1).with(1, 2, 'x').returns(5);
    gentest::expect_eq(mock_signal.emit(1, 2, 'x'), 5, "parameters from a pack of the class template");
}

void class_template_members() {
    gentest::mock<Pool<int>> mock_pool;
    EXPECT_CALL(mock_pool, used).times(1).returns(3);
    EXPECT_CALL(mock_pool, whole).times(1).returns(4);
    gentest::expect_eq(mock_pool.used(), 3, "virtual method");
    gentest::expect_eq(mock_pool.whole(), 4, "method whose constraint is satisfied");

    // Allocation uses the operators of the target.
    const auto allocated = std::make_unique<gentest::mock<Pool<int>>>();
    EXPECT_CALL(*allocated, used).times(1).returns(5);
    gentest::expect_eq(allocated->used(), 5, "allocated mock");

    gentest::mock<Pool<long>::Entry> mock_entry;
    EXPECT_CALL(mock_entry, value).times(1).returns(6L);
    gentest::expect_eq(mock_entry.value(), 6L, "member class of a class template");
}

void template_argument_values() {
    gentest::mock<TextTopic> mock_topic;
    EXPECT_CALL(mock_topic, publish).times(1).returns(1);
    gentest::expect_eq(mock_topic.publish(), 1, "string");

    gentest::mock<ValueProbe> mock_probe;
    EXPECT_CALL(mock_probe, measure).times(1).with(nullptr).returns(2);
    gentest::expect_eq(mock_probe.measure(nullptr), 2, "class types, references and floating-point values");
}

} // namespace fixture
