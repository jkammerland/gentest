#include "cases.hpp"

#include "gentest/assertions.h"
#include "gentest/runner.h"
#include "public/mock_argument_shapes_mocks.hpp"

#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <utility>

namespace fixture {

void incomparable_parameters() {
    gentest::mock<Sink> mock_sink;
    int                 seen = 0;
    EXPECT_CALL(mock_sink, subscribe).times(1).invokes([&](const std::function<void()> &callback) { callback(); });
    EXPECT_CALL(mock_sink, send).times(1).where_call([](std::span<const int> values) { return values.size() == 3; });
    EXPECT_CALL(mock_sink, dump).times(1).invokes([](std::ostream &out) { out << "dumped"; });
    EXPECT_CALL(mock_sink, put).times(1).where([](const NoEq &value) { return value.value == 4; });
    EXPECT_CALL(mock_sink, handle).times(1).invokes([&](const IAbstract &shape) { seen += shape.id(); });
    EXPECT_CALL(mock_sink, mixed).times(1).where(gentest::match::Any(), gentest::match::Eq(2));

    Sink &sink = mock_sink;
    sink.subscribe([&] { seen += 1; });
    const std::array<int, 3> values{1, 2, 3};
    sink.send(values);
    std::ostringstream out;
    sink.dump(out);
    sink.put(NoEq{4});
    sink.handle(ConcreteShape{10});
    sink.mixed(NoEq{}, 2);

    gentest::expect_eq(seen, 11, "callbacks and abstract arguments reach the actions");
    gentest::expect_eq(out.str(), std::string("dumped"), "stream arguments are passed by reference");
}

void with_owns_text() {
    gentest::mock<Text> mock_text;
    {
        // The expected values die before the calls: with() must own them.
        std::string       temporary = "payload-" + std::to_string(12345678) + "-long-enough-to-leave-the-small-buffer";
        const std::string label     = std::string("la") + "bel";
        EXPECT_CALL(mock_text, write).times(1).with(std::string(temporary));
        EXPECT_CALL(mock_text, label).times(1).with(label.c_str());
        EXPECT_CALL(mock_text, name).times(1).with(std::string_view(temporary));
        EXPECT_CALL(mock_text, nickname).times(1).with(temporary.c_str());
        EXPECT_CALL(mock_text, open).times(1).with(std::string_view(temporary));
        EXPECT_CALL(mock_text, alias).times(1).with(temporary.c_str());
        temporary.assign(temporary.size(), 'x');
    }

    const std::string expected = "payload-12345678-long-enough-to-leave-the-small-buffer";
    const std::string label    = std::string("lab") + "el";
    Text             &text     = mock_text;
    text.write(expected);
    text.label(label.c_str()); // equal content at a different address
    text.name(expected);
    text.nickname(expected);
    text.open(expected);
    text.alias(expected);
}

void with_converts_values() {
    gentest::mock<Text> mock_text;
    EXPECT_CALL(mock_text, strong).times(1).with(7);
    EXPECT_CALL(mock_text, scaled).times(1).with(2, 3);
    EXPECT_CALL(mock_text, label).times(1).with(nullptr);

    Text &text = mock_text;
    text.strong(Strong{7});
    text.scaled(2.0, 3U);
    text.label(nullptr);
}

void with_uses_own_text_comparison() {
    const char           magic[4]   = {'R', 'I', 'F', 'F'}; // no terminating zero
    char                 editable[] = "bob";
    gentest::mock<Words> mock_words;
    EXPECT_CALL(mock_words, name).times(1).with("bob");
    EXPECT_CALL(mock_words, label).times(1).with("bob");
    EXPECT_CALL(mock_words, title).times(1).with("bob");
    EXPECT_CALL(mock_words, token).times(1).with("bob");
    EXPECT_CALL(mock_words, keyword).times(1).with("bob");
    EXPECT_CALL(mock_words, keyword).times(1).with(std::string_view("bob"));
    EXPECT_CALL(mock_words, entry).times(1).with("bob");
    EXPECT_CALL(mock_words, json).times(1).with("bob");
    EXPECT_CALL(mock_words, tag).times(1).with(magic);
    EXPECT_CALL(mock_words, tag).times(1).with("\1\0\2\3");
    EXPECT_CALL(mock_words, editable).times(1).with(editable);
    EXPECT_CALL(mock_words, identifier).times(1).with("bob");

    // Every argument has the same text at another address. A token's line is not part of its text.
    const std::string text  = "bob";
    Words            &words = mock_words;
    words.name(Name(text.c_str()));
    words.label(Label(text.c_str()));
    words.title(Title(text));
    words.token(Token(text.c_str(), 12));
    words.keyword(Keyword(text, 12));
    words.keyword(Keyword(text, 13));
    words.entry(Entry(5, text));
    words.json(Json(text));
    words.tag(Tag("RIFF"));
    words.tag(Tag(std::string_view("\1\0\2\3", 4)));
    words.editable(Editable(text));
    words.identifier(Identifier(text.c_str()));
}

void with_uses_own_pointer_comparison() {
    const Widget            expected{7};
    const Widget            equal{7};
    gentest::mock<Pointers> mock_pointers;
    EXPECT_CALL(mock_pointers, inspect).times(1).with(&expected);
    mock_pointers.inspect(WidgetRef{&equal});
}

void with_borrows_owned_pointers() {
    auto  owner  = std::make_unique<Widget>(Widget{7});
    auto  shared = std::make_shared<Widget>(Widget{8});
    auto  box    = WidgetBox(std::make_unique<Widget>(Widget{9}).release());
    auto  fixed  = ConstWidgetBox(std::make_unique<Widget>(Widget{10}).release());
    int   native = 0;
    auto *raw    = owner.get();
    {
        // Adopting either raw pointer would destroy its object twice.
        gentest::mock<Pointers> mock_pointers;
        EXPECT_CALL(mock_pointers, adopt).times(1).with(raw);
        EXPECT_CALL(mock_pointers, share).times(1).with(shared.get());
        EXPECT_CALL(mock_pointers, attach).times(1).with(&native);
        EXPECT_CALL(mock_pointers, enclose).times(1).with(box.get());
        EXPECT_CALL(mock_pointers, preserve).times(1).with(fixed.get());

        Pointers &pointers = mock_pointers;
        pointers.adopt(std::move(owner));
        pointers.share(shared);
        pointers.attach(Handle{&native});
        pointers.enclose(box);
        pointers.preserve(fixed);
    }
    gentest::expect_eq(shared.use_count(), 1L);
    gentest::expect_eq(shared->id, 8, "the expectation does not own the object");
    gentest::expect_eq(box.get()->id, 9, "an implicit conversion does not own it either");
    gentest::expect_eq(fixed.widget.use_count(), 1L);
    gentest::expect_eq(fixed.get()->id, 10, "nor does one from a pointer to const");
}

void with_keeps_representable_values() {
    enum { Limit = 200 };
    const long long nanoseconds = 1'735'100'000'000'000'001;

    gentest::mock<Scalars> mock_scalars;
    EXPECT_CALL(mock_scalars, byte).times(1).with(Limit);
    EXPECT_CALL(mock_scalars, byte).times(1).with(-1);
    EXPECT_CALL(mock_scalars, word).times(1).with(-1); // the same bits as the largest value
    EXPECT_CALL(mock_scalars, word).times(1).with(3.0);
    EXPECT_CALL(mock_scalars, flag).times(1).with(1);
    EXPECT_CALL(mock_scalars, letter).times(1).with(0xFF); // also where char is signed
    EXPECT_CALL(mock_scalars, letter).times(1).with(-1);   // also where it is unsigned
    EXPECT_CALL(mock_scalars, offset).times(1).with(std::int64_t{0xFFFF'FFFF});
    EXPECT_CALL(mock_scalars, single).times(1).with(0.1); // rounded like the argument
    EXPECT_CALL(mock_scalars, single).times(1).with(2);
    EXPECT_CALL(mock_scalars, single).times(1).with(16'777'217);
    EXPECT_CALL(mock_scalars, precise).times(1).with(nanoseconds);

    Scalars &scalars = mock_scalars;
    scalars.byte(200);
    scalars.byte(255);
    scalars.word(std::numeric_limits<std::uint32_t>::max());
    scalars.word(3);
    scalars.flag(true);
    scalars.letter(static_cast<char>(0xFF));
    scalars.letter(static_cast<char>(0xFF));
    scalars.offset(-1);
    scalars.single(0.1F);
    scalars.single(2.0F);
    scalars.single(16'777'216.0F);
    scalars.precise(static_cast<double>(nanoseconds));
}

void owned_pointer_mismatch_death() {
    const auto              widget = std::make_unique<Widget>();
    gentest::mock<Pointers> mock_pointers;
    EXPECT_CALL(mock_pointers, share).times(1).with(widget.get());
    mock_pointers.share(nullptr);
}

void unrepresentable_values_death() {
    enum { Limit = 300 };

    // Every call receives what a silently converted expected value would match.
    gentest::mock<Scalars> mock_scalars;
    EXPECT_CALL(mock_scalars, byte).times(1).with(300);
    EXPECT_CALL(mock_scalars, byte).times(1).with(Limit);
    EXPECT_CALL(mock_scalars, byte).times(1).with(-129);
    EXPECT_CALL(mock_scalars, byte).times(1).with(0xFFFF'FFFFU);
    EXPECT_CALL(mock_scalars, word).times(1).with(std::uint64_t{5'000'000'000});
    EXPECT_CALL(mock_scalars, word).times(1).with(1.5);
    EXPECT_CALL(mock_scalars, word).times(1).with(1e30); // the conversion itself would be undefined
    EXPECT_CALL(mock_scalars, flag).times(1).with(2);

    Scalars &scalars = mock_scalars;
    scalars.byte(static_cast<std::uint8_t>(300U));
    scalars.byte(static_cast<std::uint8_t>(300U));
    scalars.byte(127);
    scalars.byte(255);
    scalars.word(static_cast<std::uint32_t>(std::uint64_t{5'000'000'000}));
    scalars.word(1);
    scalars.word(0);
    scalars.flag(true);
}

void text_mismatch_death() {
    gentest::mock<Text> mock_text;
    EXPECT_CALL(mock_text, label).times(1).with("expected");
    mock_text.label("actual");
}

} // namespace fixture
