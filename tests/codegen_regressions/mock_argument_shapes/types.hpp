#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>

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

    // Neither parameter is a string type, but both compare to a character pointer.
    virtual void nickname(std::optional<std::string> name) = 0;
    virtual void open(const std::filesystem::path &path)   = 0;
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

struct Pointers {
    virtual ~Pointers()                                       = default;
    virtual void adopt(std::unique_ptr<Widget> widget)        = 0;
    virtual void share(const std::shared_ptr<Widget> &widget) = 0;
    virtual void attach(Handle handle)                        = 0;
};

struct Scalars {
    virtual ~Scalars()                     = default;
    virtual void byte(std::uint8_t value)  = 0;
    virtual void word(std::uint32_t value) = 0;
    virtual void flag(bool value)          = 0;
    virtual void single(float value)       = 0;
};

} // namespace fixture
