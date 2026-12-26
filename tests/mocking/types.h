#pragma once

#include <array>
#include <cstddef>
#include <list>
#include <string>
#include <tuple>
#include <vector>

namespace mocking {

struct Calculator {
    virtual ~Calculator()                  = default;
    virtual int  compute(int lhs, int rhs) = 0;
    virtual void reset()                   = 0;
};

struct MethodNamedReturn {
    static constexpr auto method = &Calculator::reset;
    int                   value  = 0;
};

struct MethodNamedProvider {
    virtual ~MethodNamedProvider()            = default;
    virtual MethodNamedReturn current() const = 0;
};

struct Processor {
    // These user names must not hide the generated access helpers.
    using GentestOperators = int;
    using GentestProtected = int;

    virtual ~Processor() = default;

    // Leave the public entry point on the base class.
    virtual int process(int input) const final { return transform(input) + 1; }

  protected:
    virtual int transform(int input) const noexcept = 0;
    virtual int operator()(int input) const         = 0;
    virtual int operator[](int input)               = 0;
    virtual int operator+(int input)                = 0;

  private:
    int transform(double input) const;
    int operator()(double input) const;
};

struct DerivedProcessor : Processor {};

// GCC enables this warning in -Wall and reports it at the operators below when
// a generated name hides them. GCC 13 and 14 report every such name.
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 15
#pragma GCC diagnostic push
#pragma GCC diagnostic error "-Woverloaded-virtual=1"
#endif
struct QualifiedOperators {
    virtual ~QualifiedOperators() = default;

    int call(int input) const { return (*this)(input); }
    int index(int input) & { return (*this)[input]; }
    int add(int input) const & { return *this + input; }

  protected:
    virtual int operator()(int input) const           = 0;
    virtual int operator[](int input) &               = 0;
    virtual int operator+(int input) const & noexcept = 0;
};
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 15
#pragma GCC diagnostic pop
#endif

struct RefProvider {
    virtual ~RefProvider()                  = default;
    virtual int               &value()      = 0;
    virtual const std::string &name() const = 0;
    virtual const RefProvider &self() const = 0;
};

struct Ticker {
    static int                 add(int lhs, int rhs) noexcept { return lhs + rhs; }
    void                       tick(int value) { (void)value; }
    template <typename T> void tadd(T value) { (void)value; }

  protected:
    template <typename T> static T scale(T value) { return value; }

  private:
    static int scale(double value);
};

struct NoDefault {
    explicit NoDefault(int seed) noexcept : seed(seed) {}
    NoDefault(int seed, long extra) : seed(seed + static_cast<int>(extra)) {}

    template <typename T> explicit NoDefault(T seed_like, int extra) noexcept : seed(static_cast<int>(seed_like) + extra) {}

    int  seed = 0;
    void work(int) {}
};

struct NeedsInit {
    explicit NeedsInit(int seed) noexcept : seed(seed) {}
    NeedsInit(int seed, long extra) : seed(seed + static_cast<int>(extra)) {}

    template <typename T> explicit NeedsInit(T seed_like) noexcept : seed(static_cast<int>(seed_like)) {}

    template <typename T> NeedsInit(T seed_like, int extra) noexcept : seed(static_cast<int>(seed_like) + extra) {}

    virtual ~NeedsInit() = default;
    virtual int now()    = 0;

    int seed = 0;
};

struct MoveOnly {
    int value{0};
    explicit MoveOnly(int v) : value(v) {}
    MoveOnly(MoveOnly &&)                   = default;
    MoveOnly &operator=(MoveOnly &&)        = default;
    MoveOnly(const MoveOnly &)              = delete;
    MoveOnly   &operator=(const MoveOnly &) = delete;
    friend bool operator==(const MoveOnly &a, const MoveOnly &b) { return a.value == b.value; }
};

struct MOConsumer {
    void accept(MoveOnly) {}
    void accept_rvalue(MoveOnly &&) {}
};

template <typename T> using Alias = T;

struct TrackedMove {
    bool moved                                  = false;
    TrackedMove()                               = default;
    TrackedMove(const TrackedMove &)            = default;
    TrackedMove &operator=(const TrackedMove &) = default;
    TrackedMove(TrackedMove &&other) noexcept : moved(other.moved) { other.moved = true; }
    TrackedMove &operator=(TrackedMove &&other) noexcept {
        if (this != &other) {
            moved       = other.moved;
            other.moved = true;
        }
        return *this;
    }
    friend bool operator==(const TrackedMove &lhs, const TrackedMove &rhs) { return lhs.moved == rhs.moved; }
};

struct ForwardingAlias {
    template <typename T> void take(::mocking::Alias<T> &&value) { (void)value; }
};

struct TemplateTemplateFixed {
    template <template <class, std::size_t> class C> void take(C<int, 2> value) { (void)value; }
};

// The unnamed leading template parameter makes codegen synthesize a fallback
// name for it in the generated mock template head.
struct UnnamedTemplateParam {
    template <typename, typename T> void tagged(T value) { (void)value; }
};

struct TemplateTemplateCtorTarget {
    template <template <class, std::size_t> class C>
    explicit TemplateTemplateCtorTarget(C<int, 2> value) noexcept : size(static_cast<int>(value.size())) {}

    int  size = 0;
    void ping() {}
};

struct TemplateTemplatePacker {
    template <template <class...> class... Cs> void join(const std::tuple<Cs<int>...> &value) { (void)value; }
};

template <typename T> struct RefWrap {
    RefWrap()                              = default;
    RefWrap(RefWrap &&)                    = default;
    RefWrap &operator=(RefWrap &&)         = default;
    RefWrap(const RefWrap &)               = delete;
    RefWrap    &operator=(const RefWrap &) = delete;
    friend bool operator==(const RefWrap &, const RefWrap &) { return true; }
};

struct RefWrapConsumer {
    void take(RefWrap<int &>) {}
};

struct Stringer {
    void put(std::string s) { (void)s; } // NOLINT(performance-unnecessary-value-param): mocked by-value shape
};

struct Floater {
    void feed(double v) { (void)v; }
};

// NOLINTNEXTLINE(bugprone-crtp-constructor-accessibility): mocked CRTP base shape
template <typename Derived> struct Runner {
    void run(int value) { static_cast<Derived *>(this)->handle(value); }
    void handle(int) {}
};

struct DerivedRunner : Runner<DerivedRunner> {
    void handle(int) {} // NOLINT(bugprone-derived-method-shadowing-base-method): CRTP dispatch target
};

} // namespace mocking
