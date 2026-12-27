#include "cases.hpp"

#include "gentest/assertions.h"
#include "gentest/runner.h"
#include "public/mock_actions_results_mocks.hpp"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fixture {

void non_default_constructible_result() {
    gentest::mock<Factory> mock_factory;
    EXPECT_CALL(mock_factory, make_token).times(2).returns(Token{5});

    Factory &factory = mock_factory;
    gentest::expect_eq(factory.make_token().value, 5, "first result");
    gentest::expect_eq(factory.make_token().value, 5, "a copyable result is returned on every call");
}

void move_only_result() {
    gentest::mock<Factory> mock_factory;
    EXPECT_CALL(mock_factory, make_job).times(1).returns(std::make_unique<Job>(Job{3}));

    Factory                   &factory = mock_factory;
    const std::unique_ptr<Job> job     = factory.make_job();
    gentest::expect(job != nullptr, "move-only result is handed over");
    gentest::expect_eq(job ? job->id : 0, 3, "move-only result value");

    gentest::mock<Factory> mock_other;
    EXPECT_CALL(mock_other, make_job).times(2).invokes([owned = std::make_unique<Job>(Job{8})]() { return std::make_unique<Job>(*owned); });
    Factory &other = mock_other;
    gentest::expect_eq(other.make_job()->id, 8, "move-only action, first call");
    gentest::expect_eq(other.make_job()->id, 8, "move-only action, second call");
}

template <typename Signature, typename Action>
concept AcceptsAction = requires(gentest::detail::mocking::ExpectationHandle<Signature> &handle, Action action) { handle.invokes(action); };

static_assert(!AcceptsAction<const int &(), int (*)()>);
static_assert(!AcceptsAction<const int &(), const short &(*)()>);

// A by-value owner also expires when the action uses the const-reference fallback.
struct ShapeOwner {
    Shape        shape;
    const Shape &operator*() const & { return shape; }
    const Shape &operator*() && = delete;
};

struct ShapeCopy {
    Shape operator*() const { return {}; }
};

using Height = decltype(&Shape::height);
static_assert(!AcceptsAction<const int &(Shape), Height>);
static_assert(!AcceptsAction<const int &(Shape), std::reference_wrapper<Height>>);
static_assert(!AcceptsAction<const int &(std::unique_ptr<Shape>), Height>);
static_assert(!AcceptsAction<const int &(ShapeOwner), Height>);
static_assert(!AcceptsAction<const int &(const ShapeCopy &), Height>);
static_assert(!AcceptsAction<const int &(Shape), const int &(Shape::*)() const>);
static_assert(AcceptsAction<int(Shape), Height>);
static_assert(AcceptsAction<int &(Shape *), Height>);
static_assert(AcceptsAction<int &(std::reference_wrapper<Shape>), Height>);
static_assert(AcceptsAction<int &(const std::unique_ptr<Shape> &), Height>);
static_assert(AcceptsAction<const int &(const ShapeOwner &), Height>);

// The deleted overload forces the fallback that passes arguments by const reference.
template <typename Result> struct ConstOnly {
    Result operator()(int &&) = delete;
    Result operator()(const int &);
};
static_assert(!AcceptsAction<const int &(int), ConstOnly<int>>);
static_assert(AcceptsAction<const int &(int), ConstOnly<const int &>>);

// A view can borrow a live string, but an action's by-value string expires before the caller receives the view.
static_assert(!AcceptsAction<std::string_view(), std::string (*)()>);
static_assert(!AcceptsAction<std::wstring_view(), const std::wstring (*)()>);
static_assert(!AcceptsAction<std::string_view(int), ConstOnly<std::string>>);
static_assert(AcceptsAction<std::string_view(), const std::string &(*)()>);
static_assert(AcceptsAction<std::string_view(int), ConstOnly<const std::string &>>);
static_assert(AcceptsAction<std::string_view(), std::string_view (*)()>);
static_assert(AcceptsAction<std::string(), std::string (*)()>);

// A reference to a string member is only as stable as the object that owns it.
struct Person {
    std::string      name;
    std::string_view nickname;
};

using Name = decltype(&Person::name);
static_assert(!AcceptsAction<std::string_view(Person), Name>);
static_assert(!AcceptsAction<std::string_view(std::unique_ptr<Person>), Name>);
static_assert(AcceptsAction<std::string_view(Person &), Name>);
static_assert(AcceptsAction<std::string_view(const std::unique_ptr<Person> &), Name>);
static_assert(AcceptsAction<std::string_view(Person), decltype(&Person::nickname)>);
static_assert(AcceptsAction<std::string(Person), Name>);

void reference_action() {
    int                    cell = 7;
    gentest::mock<Factory> mock_factory;
    EXPECT_CALL(mock_factory, value).invokes([&]() -> const int & { return cell; });

    Factory &factory = mock_factory;
    gentest::expect(&factory.value() == &cell);

    const auto             wrapper = std::ref(cell);
    gentest::mock<Factory> wrapped;
    EXPECT_CALL(wrapped, value).invokes([&]() -> const std::reference_wrapper<int> & { return wrapper; });
    gentest::expect(&wrapped.value() == &cell);
}

void move_only_container() {
    std::vector<std::unique_ptr<Job>> jobs;
    jobs.push_back(std::make_unique<Job>(Job{17}));
    const auto *original = jobs.front().get();

    gentest::mock<Factory> mock_factory;
    EXPECT_CALL(mock_factory, make_jobs).returns(std::move(jobs));

    Factory   &factory = mock_factory;
    const auto result  = factory.make_jobs();
    gentest::expect(result.size() == 1 && result.front().get() == original && result.front()->id == 17);

    std::vector<std::vector<std::unique_ptr<Job>>> batches(1);
    batches.front().push_back(std::make_unique<Job>(Job{23}));
    gentest::mock<Factory> other;
    EXPECT_CALL(other, make_batches).returns(std::move(batches));
    EXPECT_CALL(other, numbers).times(2).returns(std::vector<int>{7, 8});

    const auto received = other.make_batches();
    gentest::expect(received.size() == 1 && received.front().size() == 1 && received.front().front() && received.front().front()->id == 23);
    const std::vector<int> expected{7, 8};
    gentest::expect_eq(other.numbers(), expected);
    gentest::expect_eq(other.numbers(), expected);
}

void stateful_action() {
    gentest::mock<Factory> mock_factory;
    EXPECT_CALL(mock_factory, next).times(3).invokes([n = 0]() mutable { return n++; });

    Factory &factory = mock_factory;
    gentest::expect_eq(factory.next(), 0, "first call");
    gentest::expect_eq(factory.next(), 1, "state survives the first call");
    gentest::expect_eq(factory.next(), 2, "state survives the second call");
}

void out_parameters() {
    gentest::mock<Factory> mock_factory;
    EXPECT_CALL(mock_factory, parse).times(1).invokes([](const std::string &text, int &out) {
        out = std::stoi(text) + 1;
        return true;
    });

    Factory &factory = mock_factory;
    int      parsed  = 0;
    gentest::expect(factory.parse("41", parsed), "action result");
    gentest::expect_eq(parsed, 42, "the action writes through the reference parameter");
}

void owning_arguments() {
    gentest::mock<Factory> mock_factory;
    int                    consumed = 0;
    std::unique_ptr<Job>   kept;
    EXPECT_CALL(mock_factory, consume).times(1).invokes([&](Buf &&buffer) {
        const Buf taken(std::move(buffer));
        consumed = taken.size;
    });
    EXPECT_CALL(mock_factory, submit).times(1).invokes([&](std::unique_ptr<Job> job) { kept = std::move(job); });

    Factory &factory = mock_factory;
    Buf      buffer(9);
    factory.consume(std::move(buffer));
    factory.submit(std::make_unique<Job>(Job{6}));
    gentest::expect_eq(consumed, 9, "rvalue argument is moved into the action");
    gentest::expect_eq(buffer.size, -1, "rvalue argument was consumed"); // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
    gentest::expect_eq(kept ? kept->id : 0, 6, "by-value move-only argument is moved into the action");
}

void borrowed_text_results() {
    char                   buffer[] = "first";
    std::string            path     = "a/first.txt";
    gentest::mock<Factory> mock_factory;
    EXPECT_CALL(mock_factory, title).times(2).returns(buffer);
    EXPECT_CALL(mock_factory, location).times(1).returns(std::string_view(path));

    // The mock returns the text it was given, not what the storage holds later.
    buffer[0] = 'F';
    path.assign(path.size(), 'x');

    Factory &factory = mock_factory;
    gentest::expect_eq(factory.title(), "first");
    gentest::expect_eq(factory.title(), "first", "a later call returns the same text");
    gentest::expect_eq(factory.location(), std::filesystem::path("a/first.txt"));
}

void member_pointer_actions() {
    gentest::mock<Factory> mock_factory;
    EXPECT_CALL(mock_factory, measure).times(1).invokes(&Shape::area);
    EXPECT_CALL(mock_factory, measure).times(1).invokes(&Shape::height);
    EXPECT_CALL(mock_factory, height_of).times(1).invokes(&Shape::height);
    EXPECT_CALL(mock_factory, resize).times(1).invokes(&Shape::widen);

    Factory &factory = mock_factory;
    Shape    shape{.width = 3, .height = 5};
    gentest::expect_eq(factory.measure(shape), 15, "member function");
    gentest::expect_eq(factory.measure(shape), 5, "data member");
    gentest::expect(&factory.height_of(shape) == &shape.height, "reference to the caller's data member");
    factory.resize(shape);
    gentest::expect_eq(shape.width, 4, "member function on a non-const reference");
}

void reference_without_action_death() {
    gentest::mock<Factory> mock_factory;
    EXPECT_CALL(mock_factory, slot).times(1);
    (void)mock_factory.slot();
}

void unexpected_reference_call_death() {
    gentest::mock<Factory> mock_factory;
    (void)mock_factory.slot();
}

void unexpected_value_call_death() {
    gentest::mock<Factory> mock_factory;
    (void)mock_factory.make_token();
}

} // namespace fixture
