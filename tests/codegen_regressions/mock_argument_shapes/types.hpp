#pragma once

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace fixture {

struct NoEq {
    int value = 0;
};

struct IAbstract {
    virtual ~IAbstract()   = default;
    virtual int id() const = 0;
};

struct ConcreteShape : IAbstract {
    explicit ConcreteShape(int id) : id_(id) {}
    int id() const override { return id_; }
    int id_ = 0;
};

// An explicit single-argument constructor: with(7) can only compare after
// converting the value to the parameter type.
struct Strong {
    explicit Strong(int value) : value(value) {}
    int         value                                      = 0;
    friend bool operator==(const Strong &, const Strong &) = default;
};

// None of these parameters can be stored by value or compared with ==.
struct Sink {
    virtual ~Sink()                                        = default;
    virtual void subscribe(std::function<void()> callback) = 0;
    virtual void send(std::span<const int> values)         = 0;
    virtual void dump(std::ostream &out)                   = 0;
    virtual void put(const NoEq &value)                    = 0;
    virtual void handle(const IAbstract &shape)            = 0;
    virtual void mixed(const NoEq &value, int count)       = 0;
};

struct Text {
    virtual ~Text()                                = default;
    virtual void write(std::string_view text)      = 0;
    virtual void label(const char *text)           = 0;
    virtual void name(const std::string &text)     = 0;
    virtual void strong(Strong value)              = 0;
    virtual void scaled(double factor, unsigned n) = 0;

    // None of these is a string type, but all compare to a character pointer.
    virtual void nickname(std::optional<std::string> name)   = 0;
    virtual void open(const std::filesystem::path &path)     = 0;
    virtual void alias(std::optional<std::string_view> name) = 0;
};

// These classes expose their text with get(), like a smart pointer exposes its
// object, but compare by content.
struct Name {
    // The implicit conversion is what makes `name == "text"` valid.
    Name(const char *text) : text(text) {}
    const char *get() const { return text.c_str(); }
    std::string text;
    friend bool operator==(const Name &, const Name &) = default;
};

struct Label {
    explicit Label(const char *text) : text(text) {}
    const char *get() const { return text.c_str(); }
    std::string text;
    friend bool operator==(const Label &label, const char *text) { return label.text == text; }
};

struct Title {
    explicit Title(std::string text) : text(std::move(text)) {}
    const char *get() const { return text.c_str(); }
    std::string text;
    friend bool operator==(const Title &, const Title &) = default;
};

// Tokens compare with text by their text only, and with each other by the line too.
struct Token {
    Token(const char *text, int line = 0) : text(text), line(line) {}
    std::string text;
    int         line                                     = 0;
    friend bool operator==(const Token &, const Token &) = default;
    friend bool operator==(const Token &token, const char *text) { return token.text == text; }
};

struct Keyword {
    explicit Keyword(std::string_view text, int line = 0) : text(text), line(line) {}
    std::string text;
    int         line                                         = 0;
    friend bool operator==(const Keyword &, const Keyword &) = default;
    friend bool operator==(const Keyword &keyword, std::string_view text) { return keyword.text == text; }
};

// Compares with text but cannot be made from it.
struct Entry {
    Entry(int value, std::string_view key) : value(value), key(key) {}
    int         value = 0;
    std::string key;
    friend bool operator==(const Entry &entry, std::string_view key) { return entry.key == key; }
};

// A character pointer converts to bool, so converting the expected text would lose it.
struct Json {
    Json(bool value) : value(value) {}
    Json(std::string text) : value(std::move(text)) {}
    std::variant<bool, std::string> value;
    friend bool                     operator==(const Json &, const Json &) = default;
    friend bool                     operator==(const Json &json, const char *text) {
        const auto *stored = std::get_if<std::string>(&json.value);
        return stored != nullptr && *stored == text;
    }
};

// Reads four bytes, which need not end with a zero or can contain one.
struct Tag {
    explicit Tag(std::string_view bytes) : bytes(bytes) {}
    std::string bytes;
    friend bool operator==(const Tag &tag, const char *raw) { return std::memcmp(tag.bytes.data(), raw, 4) == 0; }
};

struct Editable {
    explicit Editable(std::string text) : text(std::move(text)) {}
    std::string text;
    friend bool operator==(const Editable &editable, char *text) { return editable.text == text; }
};

// The result type of this `==` is known only for operands that a string compares with.
struct Identifier {
    Identifier(const char *text) : text(text) {}
    std::string                       text;
    friend bool                       operator==(const Identifier &, const Identifier &) = default;
    template <typename T> friend auto operator==(const Identifier &identifier, const T &other) { return identifier.text == other; }
};

struct Words {
    virtual ~Words()                             = default;
    virtual void name(const Name &name)          = 0;
    virtual void label(const Label &label)       = 0;
    virtual void title(const Title &title)       = 0;
    virtual void token(const Token &token)       = 0;
    virtual void keyword(const Keyword &keyword) = 0;
    virtual void entry(const Entry &entry)       = 0;
    virtual void json(const Json &json)          = 0;
    virtual void tag(const Tag &tag)             = 0;
    virtual void editable(const Editable &text)  = 0;
    virtual void identifier(const Identifier &i) = 0;
};

struct Widget {
    int id = 0;
};

// Explicitly constructible from a pointer like a smart pointer, but owns nothing.
struct Handle {
    explicit Handle(void *native) : native(native) {}
    void       *native                                     = nullptr;
    friend bool operator==(const Handle &, const Handle &) = default;
};

// Borrows a widget and compares widgets, not addresses.
struct WidgetRef {
    const Widget *widget = nullptr;
    const Widget *get() const { return widget; }
    friend bool   operator==(const WidgetRef &ref, const Widget *widget) { return ref.widget->id == widget->id; }
};

// Takes ownership without an explicit constructor, so `box == pointer` would destroy the widget.
struct WidgetBox {
    WidgetBox(Widget *widget) : widget(widget) {}
    Widget                 *get() const { return widget.get(); }
    std::unique_ptr<Widget> widget;
    friend bool             operator==(const WidgetBox &, const WidgetBox &) = default;
};

// Owns its widget although it is made from a pointer to const.
struct ConstWidgetBox {
    ConstWidgetBox(const Widget *widget) : widget(widget) {}
    const Widget                 *get() const { return widget.get(); }
    std::shared_ptr<const Widget> widget;
    friend bool                   operator==(const ConstWidgetBox &, const ConstWidgetBox &) = default;
};

struct Pointers {
    virtual ~Pointers()                                       = default;
    virtual void adopt(std::unique_ptr<Widget> widget)        = 0;
    virtual void share(const std::shared_ptr<Widget> &widget) = 0;
    virtual void attach(Handle handle)                        = 0;
    virtual void inspect(WidgetRef ref)                       = 0;
    virtual void enclose(const WidgetBox &box)                = 0;
    virtual void preserve(const ConstWidgetBox &box)          = 0;
};

struct Scalars {
    virtual ~Scalars()                     = default;
    virtual void byte(std::uint8_t value)  = 0;
    virtual void word(std::uint32_t value) = 0;
    virtual void flag(bool value)          = 0;
    virtual void letter(char value)        = 0;
    virtual void offset(int value)         = 0;
    virtual void single(float value)       = 0;
    virtual void precise(double value)     = 0;
};

} // namespace fixture
