#include "cases.hpp"

#include "gentest/assertions.h"
#include "gentest/runner.h"
#include "public/mock_generated_shapes_mocks.hpp"

#include <array>
#include <csignal>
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
    EXPECT_CALL(mock_scheduler, constraints).times(1).with(true, false).returns(6);
    // NOLINTNEXTLINE(performance-no-int-to-ptr)
    EXPECT_CALL(mock_scheduler, pointers).times(1).with(SIG_IGN, FIXTURE_NO_HANDLE).returns(7);
    EXPECT_CALL(mock_scheduler, deduced).times(1).with(std::pair{640, 480}).returns(8);
    std::string idle;
    EXPECT_CALL(mock_scheduler, named).times(1).invokes([&](detail::Named named) {
        idle = named.text;
        return named.value;
    });
    gentest::expect_eq(mock_scheduler.names(), 1, "qualified names");
    gentest::expect_eq(mock_scheduler.types(), 2, "types");
    gentest::expect_eq(mock_scheduler.macros(), 3, "macros");
    gentest::expect_eq(mock_scheduler.literals(), 4, "user-defined literals");
    gentest::expect_eq(mock_scheduler.restricted(), 5, "private and protected constants");
    gentest::expect_eq(mock_scheduler.constraints(), 6, "concepts");
    gentest::expect_eq(mock_scheduler.pointers(), 7, "pointer constants");
    gentest::expect_eq(mock_scheduler.deduced(), 8, "deduced template arguments");
    gentest::expect_eq(mock_scheduler.named(), 7, "macro that uses the text of its argument");
    gentest::expect_eq(idle, "kIdle", "text of a macro argument");

    using MockGrid = Grid<Mode, 6>;
    gentest::mock<MockGrid> mock_grid;
    EXPECT_CALL(mock_grid, cells).times(1).with(Mode::Fast, 6, 6 * static_cast<int>(sizeof(Mode))).returns(6);
    EXPECT_CALL(mock_grid, visit<int>).times(1).with(1, 2, 3).returns(7);
    int row = 0;
    EXPECT_CALL(mock_grid, members<int>).times(1).invokes([&](int, Mode value, MockGrid::Axis axis, int margin, MockGrid::Cell cell) {
        row = cell.row;
        return value == Mode::Fast && axis == MockGrid::Axis::Column ? margin : -1;
    });
    EXPECT_CALL(mock_grid, dependent<char>).times(1).with('a', Mode::Slow, false, true).returns(8);
    gentest::expect_eq(mock_grid.cells(), 6, "class template");
    gentest::expect_eq(mock_grid.visit<int>(1), 7, "member template of a class template");
    gentest::expect_eq(mock_grid.members(1), 2, "members of the class template");
    gentest::expect_eq(row, 1, "nested class of the class template");
    gentest::expect_eq(mock_grid.dependent('a'), 8, "parameters of both templates");
    gentest::expect_eq(gentest::mock<MockGrid>(5).origin, 215, "constructor template of a class template");
}

void top_level_parameter_qualifiers() {
    gentest::mock<Ledger> mock_ledger("cash", 5);
    gentest::expect_eq(mock_ledger.account, "cash", "const constructor argument");
    gentest::expect_eq(mock_ledger.balance, 5, "constructor argument whose alias is const");

    char buffer[] = "a";
    EXPECT_CALL(mock_ledger, post).times(1).with(3, "rent", buffer).returns(4);
    EXPECT_CALL(mock_ledger, adopt).times(1).invokes([](std::unique_ptr<int> entry, void (*)(int), int id) { return *entry + id; });
    gentest::mock<Tally> mock_tally;
    EXPECT_CALL(mock_tally, add).times(1).with(6).returns(7);
    EXPECT_CALL(mock_ledger, record<int>).times(1).with(8, nullptr).returns(9);

    Ledger &ledger = mock_ledger;
    gentest::expect_eq(ledger.post(3, "rent", buffer), 4, "virtual method");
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

namespace {

// True when every constrained member of Meter accepts a T.
template <class Target, class T>
concept Measures = requires(Target &target, T value) { target.typed(value); } && requires(Target &target, T value) {
    target.abbreviated(value);
} && requires(Target &target, T value) { target.trailing(value); } && requires(Target &target, T value) { target.leading(value); };

template <class Target, class T>
concept Converts = requires(Target &target, T value) { target.converted(value); };

template <class Target, class T>
concept Stores = requires(Target &target, T value) { target.store(value); };

} // namespace

void constrained_templates() {
    static_assert(Measures<Meter, int> && Measures<gentest::mock<Meter>, int>);
    static_assert(!Measures<Meter, char *> && !Measures<gentest::mock<Meter>, char *>);
    static_assert(Converts<gentest::mock<Meter>, char> && !Converts<gentest::mock<Meter>, char *>);
    static_assert(Stores<Limited<int>, int> && Stores<gentest::mock<Limited<int>>, int>);
    static_assert(!Stores<Limited<int>, long long> && !Stores<gentest::mock<Limited<int>>, long long>);

    gentest::mock<Meter> mock_meter;
    EXPECT_CALL(mock_meter, typed<int>).times(1).with(1).returns(10);
    EXPECT_CALL(mock_meter, abbreviated<int>).times(1).with(2).returns(11);
    EXPECT_CALL(mock_meter, constant<4>).times(1).returns(12);
    EXPECT_CALL(mock_meter, trailing<int>).times(1).with(3).returns(13);
    EXPECT_CALL(mock_meter, leading<double>).times(1).with(0.5).returns(14);
    EXPECT_CALL(mock_meter, kind<int>).times(1).returns(15);
    EXPECT_CALL(mock_meter, kind<double>).times(1).returns(16);
    gentest::expect<&Meter::all<int, double>>(mock_meter, "::fixture::Meter::all<int, double>").times(1).with(5, 0.5).returns(17);

    gentest::expect_eq(mock_meter.typed(1), 10, "type constraint");
    gentest::expect_eq(mock_meter.abbreviated(2), 11, "constrained auto parameter");
    gentest::expect_eq(mock_meter.constant<4>(), 12, "constrained auto template parameter");
    gentest::expect_eq(mock_meter.trailing(3), 13, "trailing requires-clause");
    gentest::expect_eq(mock_meter.leading(0.5), 14, "requires-clause after the template parameters");
    gentest::expect_eq(mock_meter.kind(1), 15, "overload for integers");
    gentest::expect_eq(mock_meter.kind(1.0), 16, "overload for floating-point values");
    gentest::expect_eq(mock_meter.all(5, 0.5), 17, "constrained parameter pack");

    gentest::mock<Limited<int>> mock_limited;
    EXPECT_CALL(mock_limited, store<char>).times(1).with('a').returns(18);
    gentest::expect_eq(mock_limited.store('a'), 18, "constraint on a parameter of the class template");
}

void default_template_arguments() {
    gentest::mock<Defaults> mock_defaults;
    EXPECT_CALL(mock_defaults, type<detail::Slot>).times(1).returns(1);
    EXPECT_CALL(mock_defaults, outer<detail::Holder>).times(1).returns(2);
    EXPECT_CALL(mock_defaults, count<3>).times(1).returns(4);
    gentest::expect_eq(mock_defaults.type(), 1, "type");
    gentest::expect_eq(mock_defaults.outer(), 2, "template");
    gentest::expect_eq(mock_defaults.count(), 4, "value");
}

void dependent_return_types() {
    static_assert(std::is_same_v<decltype(std::declval<const gentest::mock<Calculator> &>().scale(1)), long>);

    gentest::mock<Calculator> mock_calculator;
    int                       value = 0;
    EXPECT_CALL(mock_calculator, scale<int>).times(1).with(1).returns(5L);
    EXPECT_CALL(mock_calculator, pick<int>).times(1).returns_ref(value);
    EXPECT_CALL(mock_calculator, operator- <int>).times(1).with(4).returns(6);
    EXPECT_CALL(mock_calculator, twice).times(1).with(2).returns(7);
    gentest::expect<&Calculator::sum<int, long>>(mock_calculator, "::fixture::Calculator::sum<int, long>").times(1).returns(8L);

    gentest::expect_eq(mock_calculator.scale(1), 5L, "parameter and member of the target");
    gentest::expect_eq(mock_calculator - 4, 6, "operator template");
    gentest::expect_eq(mock_calculator.twice(2), 7, "auto deduced from the body of an ordinary method");
    gentest::expect_eq(mock_calculator.sum(1, 2L), 8L, "parameter pack");
    gentest::expect_eq(&std::move(mock_calculator).pick(value), &value, "reference from an rvalue-qualified method");

    gentest::mock<Converter> mock_converter;
    EXPECT_CALL(mock_converter, convert<int>).times(1).with(3).returns(9);
    EXPECT_CALL(mock_converter, round<int>).times(1).with(4).returns(10);
    gentest::expect_eq(mock_converter.convert(3), 9, "overload next to a deleted one");
    gentest::expect_eq(mock_converter.round(4), 10, "overload next to a final one");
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

void private_types_in_signatures() {
    gentest::mock<Session> mock_session(4);
    gentest::expect_eq(mock_session.id, 40, "constructor without private types");
    gentest::expect_eq(gentest::mock<Session>(2.0).id, 3, "constrained constructor");
    static_assert(!std::is_constructible_v<gentest::mock<Session>, const char *>);

    // The caller obtains the key without naming its type.
    const gentest::mock<Session> keyed(Session::key(), 5);
    gentest::expect_eq(keyed.id, 5, "constructor with a private type");

    EXPECT_CALL(mock_session, send).times(1).returns(6);
    EXPECT_CALL(mock_session, tagged<int>).times(1).with(1, 2).returns(7);
    gentest::expect_eq(mock_session.send(), 6, "virtual method");
    gentest::expect_eq(mock_session.tagged(1, 2), 7, "private alias of a public type");
    gentest::expect_eq(mock_session.keyed(nullptr), 1, "method with a private type runs the original");
}

void inherited_constructors() {
    gentest::mock<Client> mock_client(80);
    gentest::expect_eq(mock_client.port, 80, "inherited constructor");
    gentest::expect_eq(mock_client.retries, 3, "default argument of an inherited constructor");
    EXPECT_CALL(mock_client, ping).times(1).returns(1);
    gentest::expect_eq(mock_client.ping(), 1, "virtual method");

    long port = 90;
    gentest::expect_eq(gentest::mock<Client>(&port).port, 90, "inherited constructor template");

    // A mock of a type without virtual functions accepts the same arguments.
    gentest::mock<PlainClient> mock_plain(80, 1);
    EXPECT_CALL(mock_plain, ping).times(1).returns(2);
    gentest::expect_eq(mock_plain.ping(), 2, "type without virtual functions");
    gentest::expect_eq(connect_plain(80).ping(), 80, "original");
    static_assert(!std::is_constructible_v<PlainClient, std::string>);
    static_assert(!std::is_constructible_v<gentest::mock<PlainClient>, std::string>);

    // The mock has a default constructor of its own.
    gentest::mock<RetryClient> mock_retry;
    EXPECT_CALL(mock_retry, ping).times(1).returns(3);
    gentest::expect_eq(mock_retry.ping(), 3, "constructor with only default arguments");
    gentest::expect_eq(mock_retry.retries, 3, "default argument");
    gentest::expect_eq(gentest::mock<RetryClient>(5).retries, 5, "argument instead of the default");
    gentest::mock<PlainRetryClient> mock_plain_retry;
    EXPECT_CALL(mock_plain_retry, ping).times(1).returns(4);
    gentest::expect_eq(mock_plain_retry.ping(), 4, "type without virtual functions and only default arguments");

    gentest::mock<RestrictedClient> mock_restricted;
    EXPECT_CALL(mock_restricted, ping).times(1).returns(5);
    gentest::expect_eq(mock_restricted.ping(), 5, "protected constructor");
    gentest::expect_eq(mock_restricted.level, 1, "default argument of a protected constructor");
    gentest::expect_eq(gentest::mock<RestrictedClient>(6).level, 6, "argument of a protected constructor");
}

// A target can inherit constructors that nothing can call. The mock cannot call
// them either, and works with the others.
void unusable_inherited_constructors() {
    gentest::mock<SocketClient> mock_socket(Socket{7});
    EXPECT_CALL(mock_socket, ping).times(1).returns(1);
    gentest::expect_eq(mock_socket.ping(), 1, "deleted constructor");
    gentest::expect_eq(mock_socket.socket.handle, 7, "constructor of the target");
    static_assert(!std::is_constructible_v<gentest::mock<SocketClient>, int>);

    gentest::mock<RelayClient> mock_relay("relay");
    EXPECT_CALL(mock_relay, ping).times(1).returns(2);
    gentest::expect_eq(mock_relay.ping(), 2, "ambiguous constructor");
    gentest::expect_eq(mock_relay.name, "relay", "constructor of one base");
    static_assert(!std::is_constructible_v<gentest::mock<RelayClient>, int>);

    gentest::mock<SocketCache> mock_cache(8, Socket{9});
    EXPECT_CALL(mock_cache, find).times(1).returns(3);
    gentest::expect_eq(mock_cache.find(), 3, "default argument that does not compile");
    gentest::expect_eq(mock_cache.first.handle, 9, "argument instead of the default");
}

void constructors_of_standard_bases() {
    gentest::mock<Names> mock_names{"first", "second"};
    EXPECT_CALL(mock_names, total).times(1).returns(1);
    gentest::expect_eq(mock_names.total(), 1, "std::vector");
    gentest::expect_eq(mock_names.size(), std::size_t{2}, "initializer list");
    gentest::expect_eq(gentest::mock<Names>(3, "same").back(), "same", "count and value");

    gentest::mock<Title> mock_title("abc");
    EXPECT_CALL(mock_title, width).times(1).returns(2);
    gentest::expect_eq(mock_title.width(), 2, "std::string");
    gentest::expect_eq(mock_title.size(), std::size_t{3}, "text");
    gentest::expect(gentest::mock<Title>().empty(), "default constructor");

    gentest::mock<PlainNames> mock_plain_names;
    EXPECT_CALL(mock_plain_names, total).times(1).returns(3);
    gentest::expect_eq(mock_plain_names.total(), 3, "std::vector without virtual functions");
    gentest::mock<PlainTitle> mock_plain_title("abc");
    EXPECT_CALL(mock_plain_title, width).times(1).returns(4);
    gentest::expect_eq(mock_plain_title.width(), 4, "std::string without virtual functions");
}

void names_of_generated_members() {
    gentest::mock<Shadow> mock_shadow;
    EXPECT_CALL(mock_shadow, level).times(1).returns(1);
    EXPECT_CALL(mock_shadow, tag<int>).times(1).returns(2);
    gentest::expect_eq(mock_shadow.level(Shadow::detail::High, {}), 1, "virtual method");
    gentest::expect_eq(mock_shadow.tag(1, {}), 2, "member template");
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
