#pragma once

#include <array>
#include <cstdarg>
#include <cstddef>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

// gentest has a namespace of the same name: inside namespace gentest the
// spelling `detail::kSlots` does not reach these.
namespace detail {
inline constexpr std::size_t kSlots = 3;
inline constexpr std::size_t kExtra = 1;

template <typename T> inline constexpr bool kNoThrowCall = !std::is_void_v<T>;
} // namespace detail

namespace fixture {

// Parameter names that used to collide with locals of the generated dispatch.
struct Authorizer {
    virtual ~Authorizer()                                                                    = default;
    virtual bool authorize(const std::string &token)                                         = 0;
    virtual bool refresh(const std::string &token, const std::string &fallback_token)        = 0;
    virtual int  internals(int gentest_mock_state_, int method_name, int id, int args) const = 0;
};

// Function parameter packs in member templates and template constructors.
struct Emitter {
    Emitter() = default;
    template <class... Ts> explicit Emitter(int seed, Ts &&...extra) : seed(seed + static_cast<int>(sizeof...(extra))) {}

    template <class... Ts> void emit(Ts &&...args) { ((void)args, ...); }
    template <class... Ts> int  count(int first, Ts... rest) {
        ((void)rest, ...);
        return first;
    }

    int seed = 0;
};

// Template argument lists directly after an operator name.
struct Bus {
    template <class T> Bus &operator<<(const T &value) {
        (void)value;
        return *this;
    }
    template <class T> bool operator<(const T &value) const {
        (void)value;
        return false;
    }

  protected:
    template <class method> method operator[](method key) const { return key; }
};

// Expressions inside as-written member template signatures.
struct Slots {
    template <class T> void fill(const std::array<T, detail::kSlots> &values) { (void)values; }
    template <class T> void grow(const std::array<T, detail::kSlots + detail::kExtra> &values) { (void)values; }
#if !defined(_MSC_VER)
    // MSVC 19.44 cannot compile a value-dependent noexcept-specifier on a
    // function-pointer parameter ("'T': undeclared identifier"), even in this
    // declaration. The guard must not depend on the compiler front end: codegen
    // parses Windows sources with the same _MSC_VER-defining command line.
    template <class T> void call(void (*callback)(T) noexcept(detail::kNoThrowCall<T>), T value) { callback(value); }
#endif
};

// Top-level qualifiers on by-value parameters, which are not part of the
// function type.
struct Ledger {
    using Count = const int;

    // NOLINTNEXTLINE(performance-unnecessary-value-param): by value on purpose
    Ledger(const std::string account, Count opening) : account(account), balance(opening) {}
    virtual ~Ledger()                                                                      = default;
    virtual int post(const int amount, const std::string note, char *const buffer)         = 0;
    virtual int adopt(const std::unique_ptr<int> entry, void (*const done)(int), Count id) = 0;

    template <class T> int      record(const T value, T *const out) { return static_cast<int>(value) + (out != nullptr ? 1 : 0); }
    template <class... Ts> void record_all(const Ts... values) { ((void)values, ...); }

    std::string account;
    int         balance = 0;
};

// The type behind va_list has a reserved name on some platforms.
struct Printer {
    virtual ~Printer()                                              = default;
    virtual int  print(const char *format, va_list args)            = 0;
    virtual int  resume(va_list &args)                              = 0;
    virtual void set_sink(int (*sink)(const char *format, va_list)) = 0;

    template <class T> int scan(T *out, va_list args) { return static_cast<int>(*out = va_arg(args, T)); }
};

// The same parameters on methods that are not virtual.
struct Tally {
    int add(const int amount) { return amount; }
    int count(int number, va_list args) { return number + va_arg(args, int); }
};

} // namespace fixture
