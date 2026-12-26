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
    virtual int literal(int n = 5)                   = 0;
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

enum class Color { Red, Blue };

#define GENTEST_DEFAULT(value) (value)
#define GENTEST_DEFAULT_WIDTH  unsigned char
// NOLINTNEXTLINE(bugprone-macro-parentheses): the operator alone expands between two operands.
#define GENTEST_DEFAULT_OP +
struct Defaults {
    using Byte = unsigned char;
    enum class Mode : unsigned char {};
    static constexpr int slots                                                           = 2;
    static constexpr int seed                                                            = 5;
    virtual int          width(int count = sizeof(Mode), int pair = sizeof(Mode[slots])) = 0;
    explicit Defaults(int id, Color color = Color::Blue) : id(id), color(color) {}
    virtual ~Defaults()                                                     = default;
    virtual int read(Color color = Color::Red)                              = 0;
    virtual int sample(int a = 1, int b = GENTEST_DEFAULT(seed), int c = 3) = 0;
    // NOLINTNEXTLINE(modernize-avoid-c-style-cast): exercise C-style casts in inherited defaults.
    virtual int narrow(int value = (Byte)256)                      = 0;
    virtual int measure(int value = sizeof(GENTEST_DEFAULT_WIDTH)) = 0;
    virtual int combine(int value = 2 GENTEST_DEFAULT_OP 3)        = 0;
    int         id;
    Color       color;
};
#undef GENTEST_DEFAULT
#undef GENTEST_DEFAULT_WIDTH
#define GENTEST_DEFAULT_WIDTH unsigned
#undef GENTEST_DEFAULT_OP
#define GENTEST_DEFAULT_OP *

struct DerivedDefaults : Defaults {
    using Byte = unsigned;
    enum class Mode : unsigned long long {};
    using Defaults::Defaults;
    static constexpr int seed = 10;
};

class Locked {
    struct Key {};
    using Id = int;

  public:
    explicit Locked(Key, int) {}
    explicit Locked(int) {}
    virtual ~Locked()              = default;
    virtual int            value() = 0;
    template <class T> int put(Id id, T) { return id; }
};

template <class Derived> struct Lazy {
  protected:
    // The test needs two protected constructors, only one of which is usable.
    // NOLINTBEGIN(bugprone-crtp-constructor-accessibility)
    Lazy() = default;
    explicit Lazy(int value) { static_cast<Derived *>(this)->init(value); }
    // NOLINTEND(bugprone-crtp-constructor-accessibility)
};

struct Idle : Lazy<Idle> {
    using Lazy::Lazy;
    Idle()              = default;
    virtual ~Idle()     = default;
    virtual int value() = 0;
};

struct Root {
    explicit Root(int id) : id(id) {}
    int id;
};
struct First : Root {
    using Root::Root;
};
struct Second : Root {
    using Root::Root;
};
struct Diamond : First, Second {
    using First::First;
    using Second::Second;
    explicit Diamond(const char *) : First(1), Second(2) {}
    virtual ~Diamond()  = default;
    virtual int value() = 0;
};

} // namespace fixture
