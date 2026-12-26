#pragma once

#include <array>
#include <concepts>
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

    // NOLINTNEXTLINE(performance-unnecessary-value-param): exercise top-level const.
    Ledger(const std::string account, Count opening) : account(account), balance(opening) {}
    virtual ~Ledger()                                                                      = default;
    virtual int post(const int amount, const std::string note, char *const buffer)         = 0;
    virtual int adopt(const std::unique_ptr<int> entry, void (*const done)(int), Count id) = 0;

    int                         plain(const int amount) { return amount; }
    template <class T> int      record(const T value, T *const out) { return static_cast<int>(value) + (out != nullptr ? 1 : 0); }
    template <class... Ts> void record_all(const Ts... values) { ((void)values, ...); }

    std::string account;
    int         balance = 0;
};

// Parameters without a name of their own. A pack of the class template gives
// all of its parameters the same name.
struct Unnamed {
    virtual ~Unnamed()                    = default;
    virtual int swap(int arg1, int)       = 0;
    virtual int shift(int, int arg0, int) = 0;
};
template <class... Args> struct Signal {
    virtual ~Signal()                                = default;
    virtual int emit(int args0, const Args &...args) = 0;
};

// Members of a class template that this specialization does not have, and
// members that a mock does not replace.
template <class T> struct Pool {
    Pool()
        requires std::integral<T>
    = default;
    explicit Pool(int)
        requires std::floating_point<T>
    {}
    virtual ~Pool()          = default;
    virtual int used() const = 0;
    int         whole()
        requires std::integral<T>
    {
        return 1;
    }
    int fraction()
        requires std::floating_point<T>
    {
        return 2;
    }
    static void *operator new(std::size_t size) { return ::operator new(size); }
    static void *operator new[](std::size_t) = delete;
    static void  operator delete(void *memory) { ::operator delete(memory); }

    struct Entry {
        virtual ~Entry()        = default;
        virtual T value() const = 0;
    };
};

// Nested names that the generated class also uses.
struct Shadow {
    enum class detail { Low, High };
    struct gentest {};
    struct Target {};
    virtual ~Shadow()                            = default;
    virtual int            level(detail, Target) = 0;
    template <class T> int tag(T, gentest) { return 1; }
};

} // namespace fixture
