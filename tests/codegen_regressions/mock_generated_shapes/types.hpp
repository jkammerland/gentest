#pragma once

#include <array>
#include <chrono>
#include <concepts>
#include <csignal>
#include <cstdarg>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

// gentest has a namespace of the same name: inside namespace gentest the
// spelling `detail::kSlots` does not reach these.
namespace detail {
inline constexpr std::size_t kSlots = 3;
inline constexpr std::size_t kExtra = 1;

template <typename T> inline constexpr bool kNoThrowCall = !std::is_void_v<T>;

template <class T, class U>
concept Fits = sizeof(T) <= sizeof(U);

template <class T> struct Holder {
    T value;
};

struct Slot {
    int index;
};

struct Named {
    int         value;
    const char *text;
};
} // namespace detail

namespace fixture {

// Parameter names that used to collide with locals of the generated dispatch.
struct Authorizer {
    virtual ~Authorizer()                                                                    = default;
    virtual bool authorize(const std::string &token)                                         = 0;
    virtual bool refresh(const std::string &token, const std::string &fallback_token)        = 0;
    virtual int  internals(int gentest_mock_state_, int method_name, int id, int args) const = 0;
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

#define FIXTURE_CLAMPED(value) ((value) > kMaxRetries ? kMaxRetries : (value))
#define FIXTURE_LAST_MODE      Mode::Slow
#define FIXTURE_DELAY          5ms
#define FIXTURE_NO_HANDLE      ((Handle)(-1))
#define FIXTURE_NAMED(value)                                                                                                               \
    ::detail::Named { value, #value }

// Default arguments that are looked up in this namespace, not in gentest.
using namespace std::chrono_literals;
using namespace std::string_view_literals;

enum class Mode { Fast, Slow };
using Buffer = int *;
using Handle = void *;

template <class T>
concept Number = std::integral<T> || std::floating_point<T>;

namespace limits {
inline constexpr int kDepth = 2;
} // namespace limits

inline constexpr int kMaxRetries = 4;

struct Options {
    int        depth = 1;
    static int defaults(int depth) { return depth * 10; }
};

class Scheduler {
    static constexpr int kPrivate = 3;

  protected:
    enum class Lane { Left, Right };

  public:
    explicit Scheduler(int workers, Mode mode = Mode::Slow) : workers(workers), mode(mode) {}
    virtual ~Scheduler() = default;

    virtual int names(Mode mode = Mode::Slow, int depth = limits::kDepth, int scaled = Options::defaults(limits::kDepth)) = 0;
    // NOLINTBEGIN(modernize-avoid-c-style-cast): the mock repeats each form
    virtual int types(Mode cast = static_cast<Mode>(1), Mode call = Mode(1), Mode old = (Mode)1, int size = int(sizeof(Options)),
                      Buffer buffer = Buffer(), const std::vector<Mode> &modes = {Mode::Fast, Mode::Slow}, std::vector<int> empty = {}) = 0;
    // NOLINTEND(modernize-avoid-c-style-cast)
    virtual int macros(int clamped = FIXTURE_CLAMPED(kMaxRetries + 1), Mode mode = FIXTURE_LAST_MODE)              = 0;
    virtual int literals(std::chrono::milliseconds wait = 5ms, std::chrono::milliseconds delay = FIXTURE_DELAY,
                         std::string_view name = "a\"b"sv)                                                         = 0;
    virtual int restricted(int value = kPrivate, int sum = kPrivate + 1, int lane = static_cast<int>(Lane::Right)) = 0;
    virtual int constraints(bool number = Number<int>, bool other = Number<Mode>)                                  = 0;

    // Constants that C headers define as numbers converted to pointers.
    // NOLINTNEXTLINE(performance-no-int-to-ptr)
    virtual int pointers(void (*handler)(int) = SIG_IGN, Handle handle = FIXTURE_NO_HANDLE) = 0;
    virtual int deduced(std::pair<int, int> size = std::pair{640, 480})                     = 0;

    // The macro also uses the text of its argument.
    static constexpr int kIdle                                            = 7;
    virtual int          named(detail::Named idle = FIXTURE_NAMED(kIdle)) = 0;

    int  workers;
    Mode mode;
};

// The arguments of the class template replace its parameters.
template <class T, int Size> struct Grid {
    using value_type = T;
    enum class Axis { Row, Column };
    struct Cell {
        T   value{};
        int row = 1;
    };
    static constexpr int kMargin = 2;

    Grid() = default;
    template <class U>
    explicit Grid(U start, Axis axis = Axis::Column, int margin = kMargin)
        : origin(static_cast<int>(start) + static_cast<int>(axis) * 10 + margin * 100) {}
    virtual ~Grid()                                                                                  = default;
    virtual int cells(T value = T{}, int size = Size, int area = Size * static_cast<int>(sizeof(T))) = 0;

    template <class U> int visit(U first, U second = U{2}, int size = 3) { return static_cast<int>(first + second) + size; }
    template <class U> int members(U, value_type value = value_type{}, Axis axis = Axis::Column, int margin = kMargin, Cell = Cell{}) {
        return static_cast<int>(value) + static_cast<int>(axis) + margin;
    }
    template <class U> int dependent(U, T value = T::Slow, bool wide = (sizeof(U) > sizeof(T)), bool number = Number<U>) {
        return static_cast<int>(value) + static_cast<int>(wide) + static_cast<int>(number);
    }

    int origin = 0;
};

// Constraints on member templates. The mock accepts the same arguments.
struct Meter {
    template <Number T> int                   typed(T value) { return static_cast<int>(value); }
    int                                       abbreviated(const Number auto &value) { return static_cast<int>(value); }
    template <std::convertible_to<int> T> int converted(T value) { return value; }
    template <Number... Ts> int               all(Ts... values) { return static_cast<int>((values + ... + 0)); }
    template <Number auto Value> int          constant() { return static_cast<int>(Value); }
    template <class T>
    int trailing(T value)
        requires Number<T>
    {
        return static_cast<int>(value);
    }
    template <class T>
        requires Number<T>
    int leading(T value) const {
        return static_cast<int>(value);
    }
    // These overloads differ only in their constraints.
    template <class T>
        requires std::integral<T>
    int kind(T) {
        return 1;
    }
    template <class T>
        requires std::floating_point<T>
    int kind(T) {
        return 2;
    }
};

// The constraint of a member template can name a parameter of its class template.
template <class U> struct Limited {
    virtual ~Limited()                             = default;
    virtual int                      limit() const = 0;
    template <detail::Fits<U> T> int store(T value) { return static_cast<int>(value); }
};

// Default template arguments that are looked up in the global namespace.
struct Defaults {
    template <class T = detail::Slot> int                        type() { return static_cast<int>(sizeof(T)); }
    template <template <class> class Outer = detail::Holder> int outer() { return static_cast<int>(sizeof(Outer<int>)); }
    template <std::size_t Count = detail::kSlots> int            count() { return static_cast<int>(Count); }
};

// Return types that only the method itself can spell.
struct Calculator {
    long factor = 2;

    template <class T> auto            scale(T value) const -> decltype(value + factor) { return value + factor; }
    template <class T> auto            pick(T &value)            &&-> decltype((value)) { return value; }
    template <class... Ts> static auto sum(Ts... values) -> decltype((values + ...)) { return (values + ...); }
    template <class T> auto            operator-(T value) -> decltype(value - 1) { return value - 1; }
    template <class T> auto            deduced(T value) { return value; }
    auto                               twice(int value) { return value * 2; }
};

// The mock does not replace every overload of these names.
struct Converter {
    virtual ~Converter() = default;

    template <class T> auto convert(T value) -> decltype(value + 1) { return value + 1; }
    int                     convert(const char *) = delete;
    template <class T> auto round(T value) -> decltype(value + 1) { return value + 1; }
    virtual int             round(const char *) final { return 1; }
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

// Only code that can name Key may use the first constructor.
class Session {
    struct Key {};
    using Id = int;

  public:
    Session(Key, int id) : id(id) {}
    explicit Session(int id) : id(id * 10) {}
    template <class T>
        requires std::floating_point<T>
    explicit Session(T id) : id(static_cast<int>(id) + 1) {}
    virtual ~Session() = default;
    virtual int send() = 0;

    template <class T> int tagged(Id tag, T value) { return tag + static_cast<int>(value); }
    int                    keyed(const Key *) { return 1; }

    static Key key() { return {}; }

    int id;
};

// Inherited constructors.
template <class T> struct Connection {
    explicit Connection(T port, int retries = 3) : port(port), retries(retries) {}
    template <class U> explicit Connection(U *other) : port(static_cast<T>(*other)), retries(0) {}
    T   port;
    int retries;
};
struct Client : Connection<int> {
    using Connection::Connection;
    virtual ~Client()  = default;
    virtual int ping() = 0;
};
struct PlainClient : Connection<int> {
    using Connection::Connection;
    int ping() { return port; }
};
inline PlainClient connect_plain(int port) {
    PlainClient client(port);
    return client;
}

// Every argument of the inherited constructor has a default.
struct Retry {
    explicit Retry(int retries = 3) : retries(retries) {}
    int retries;
};
struct RetryClient : Retry {
    using Retry::Retry;
    virtual ~RetryClient() = default;
    virtual int ping()     = 0;
};
struct PlainRetryClient : Retry {
    using Retry::Retry;
    int ping() { return retries; }
};

// A member without a default constructor deletes the inherited constructors.
struct Socket {
    explicit Socket(int handle) : handle(handle) {}
    int handle;
};
struct SocketClient : Connection<int> {
    using Connection::Connection;
    explicit SocketClient(Socket socket) : Connection(1), socket(socket) {}
    virtual ~SocketClient() = default;
    virtual int ping()      = 0;
    Socket      socket;
};

// `RelayClient(1)` is ambiguous.
struct Relay {
    Relay() = default;
    explicit Relay(int hops) : hops(hops) {}
    explicit Relay(const char *name) : name(name) {}
    int         hops = 0;
    std::string name;
};
struct RelayClient : Retry, Relay {
    using Relay::Relay;
    using Retry::Retry;
    virtual ~RelayClient() = default;
    virtual int ping()     = 0;
};

// A default argument that only some arguments of the class template allow.
template <class T> struct Cache {
    explicit Cache(int size, T first = T{}) : size(size), first(first) {}
    int size;
    T   first;
};
struct SocketCache : Cache<Socket> {
    using Cache::Cache;
    virtual ~SocketCache()   = default;
    virtual int find() const = 0;
};

// The constructor stays protected in the class that inherits it.
class Restricted {
  protected:
    explicit Restricted(int level = 1) : level(level) {}

  public:
    int level;
};
struct RestrictedClient : Restricted {
    using Restricted::Restricted;
    virtual ~RestrictedClient() = default;
    virtual int ping()          = 0;
};

// Standard containers declare constructors with names of the implementation.
struct Names : std::vector<std::string> {
    using std::vector<std::string>::vector;
    virtual ~Names()          = default;
    virtual int total() const = 0;
};
struct PlainNames : std::vector<std::string> {
    using std::vector<std::string>::vector;
    int total() const { return static_cast<int>(size()); }
};
struct Title : std::string {
    using std::string::basic_string;
    virtual ~Title()          = default;
    virtual int width() const = 0;
};
struct PlainTitle : std::string {
    using std::string::basic_string;
    int width() const { return static_cast<int>(size()); }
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

// Values of class-type template parameters.
template <std::size_t Size> struct FixedString {
    // NOLINTNEXTLINE(google-explicit-constructor): converts a string literal
    constexpr FixedString(const char (&literal)[Size]) {
        for (std::size_t i = 0; i < Size; ++i) {
            text[i] = literal[i];
        }
    }
    char text[Size]{};
};
struct Point {
    int x;
    int y;
};
struct Marker : Point {
    Mode       mode;
    char       tag[2];
    float      weight;
    const int *slot;
    int Point::*axis;
};
inline int slots[3] = {};
inline int spare    = 0;
// MSVC does not accept the address of an array element in a class value that is
// a template argument.
#if defined(_MSC_VER)
inline constexpr int *kMarkerSlot = &spare;
#else
inline constexpr int *kMarkerSlot = &slots[2];
#endif
inline Point origin{};

template <FixedString Name> struct Topic {
    virtual ~Topic()      = default;
    virtual int publish() = 0;
};
template <detail::Slot Value, Marker Mark, int *Element, int &Member, double Rate> struct Probe {
    virtual ~Probe()                   = default;
    virtual int measure(const Probe *) = 0;
};
using TextTopic = Topic<"a\"b\\\n1">;
using ValueProbe =
    Probe<detail::Slot{2}, Marker{{.x = 1, .y = 2}, Mode::Slow, {'a', 'b'}, 1.5F, kMarkerSlot, &Point::y}, &slots[1], origin.y, 0.1>;

} // namespace fixture
