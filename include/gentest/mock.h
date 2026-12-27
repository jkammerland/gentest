#pragma once

// GMock/Trompeloeil mock targets compile their DEFS without the gentest runtime.
// There, this header only declares the gentest::mock<T> marker.
#ifdef GENTEST_MOCK_FORWARD_ONLY
#include "gentest/mock_fwd.h"
#else

#include "gentest/format_value.h"
#include "gentest/matchers.h"
#include "gentest/mock_fwd.h"
#include "gentest/runner.h"

#include <array>
#include <atomic>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <deque>
#include <exception>
#include <filesystem>
#include <fmt/core.h>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <typeinfo>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gentest {

namespace detail::mocking {

constexpr std::size_t hash_text(std::string_view text) noexcept {
    auto value = static_cast<std::size_t>(14695981039346656037ull); // FNV-1a offset basis
    for (const char c : text) {
        value ^= static_cast<std::size_t>(static_cast<unsigned char>(c));
        value *= static_cast<std::size_t>(1099511628211ull);
    }
    return value;
}

// Compiler-spelled name of T with static storage. Identities compare the text,
// so they need no RTTI and stay equal across shared-library boundaries.
template <class T> constexpr std::string_view type_token() noexcept {
#if defined(__clang__) || defined(__GNUC__)
    return __PRETTY_FUNCTION__;
#elif defined(_MSC_VER)
    return __FUNCSIG__;
#else
    return {};
#endif
}

template <class T> struct TypeToken {
    static constexpr std::string_view text = type_token<T>();
    static constexpr std::size_t      hash = hash_text(text);
};

constexpr bool same_token(std::string_view lhs, std::string_view rhs) noexcept {
    return lhs.size() == rhs.size() && (lhs.data() == rhs.data() || lhs == rhs);
}

// Identifies one mocked method: the member-pointer type (declaring class and
// signature) plus either the pointer's object representation or a
// compile-time token. The type keeps methods apart whose pointer values
// coincide, such as the first virtual of two different base classes.
struct MethodIdentity {
    static constexpr std::size_t word_count = 4;

    std::string_view                    type;
    std::string_view                    name;
    std::array<std::size_t, word_count> words{};
    std::size_t                         hash = 0;

    template <class MethodPtr> static MethodIdentity from(MethodPtr ptr) noexcept {
        static_assert(sizeof(MethodPtr) <= sizeof(std::size_t) * word_count, "unsupported member pointer representation");
        MethodIdentity id;
        id.type = TypeToken<MethodPtr>::text;
        std::memcpy(static_cast<void *>(id.words.data()), static_cast<const void *>(std::addressof(ptr)), sizeof(MethodPtr));
        id.hash = TypeToken<MethodPtr>::hash;
        for (const std::size_t word : id.words) {
            id.hash = (id.hash ^ word) * static_cast<std::size_t>(1099511628211ull);
        }
        return id;
    }

    // `name` must have static storage duration.
    template <class MethodPtr> static constexpr MethodIdentity named(std::string_view name) noexcept {
        MethodIdentity id;
        id.type = TypeToken<MethodPtr>::text;
        id.name = name;
        id.hash = TypeToken<MethodPtr>::hash ^ hash_text(name);
        return id;
    }

    bool operator==(const MethodIdentity &other) const noexcept {
        return hash == other.hash && words == other.words && same_token(type, other.type) && same_token(name, other.name);
    }
};

template <typename T> struct MethodTraits;

// A cast may drop noexcept. Both spellings must use the same dispatch key,
// even for a member template whose arguments the pointer type cannot recover.
template <class Method> constexpr auto method_key(Method method) noexcept {
    if constexpr (requires { typename MethodTraits<Method>::ThrowingPointer; }) {
        return static_cast<typename MethodTraits<Method>::ThrowingPointer>(method);
    } else {
        return method;
    }
}

#if defined(_MSC_VER)
// Use the same token for selection and dispatch. Runtime addresses can
// coincide after identical code folding.
template <auto Method, class Exact = decltype(Method)> consteval std::string_view method_constant_token() noexcept { return __FUNCSIG__; }
#endif

template <auto Method, class Exact = decltype(Method)> inline MethodIdentity method_constant_identity() noexcept {
    if constexpr (!std::is_same_v<decltype(method_key(Method)), decltype(Method)>) {
        return method_constant_identity<method_key(Method)>();
    }
#if defined(_MSC_VER)
    static constexpr MethodIdentity id = MethodIdentity::named<decltype(Method)>(method_constant_token<Method, Exact>());
    return id;
#else
    return MethodIdentity::from(Method);
#endif
}

template <class Method, class Owner> inline constexpr bool   is_member_of                           = false;
template <class Function, class Owner> inline constexpr bool is_member_of<Function Owner::*, Owner> = true;

// Keep the owner dependent so a deleted operator= makes the requirement false.
template <class Method, class Owner>
inline constexpr bool is_non_assignment_member = is_member_of<Method, Owner> && !requires { static_cast<Method>(&Owner::operator=); };

template <class Method, class Owner> inline constexpr bool is_template_pointer = is_member_of<Method, Owner> || std::is_pointer_v<Method>;

template <auto Selected, auto Declaration> consteval bool may_name_constant_method(bool allow_owner_conversion) {
    using SelectedType    = decltype(method_key(Selected));
    using DeclarationType = decltype(method_key(Declaration));
    if constexpr (std::is_same_v<SelectedType, DeclarationType>) {
        using SelectedValue    = std::integral_constant<SelectedType, method_key(Selected)>;
        using DeclarationValue = std::integral_constant<DeclarationType, method_key(Declaration)>;

#if defined(_MSC_VER)
        // MSVC can give the same virtual member different template argument
        // identities when selected through EXPECT_CALL and an explicit cast.
        if constexpr (std::is_member_function_pointer_v<SelectedType> && !std::is_same_v<SelectedValue, DeclarationValue>) {
            return method_constant_token<method_key(Selected)>() == method_constant_token<method_key(Declaration)>();
        }
#endif
        return std::is_same_v<SelectedValue, DeclarationValue>;
    } else {
        return allow_owner_conversion && std::is_convertible_v<DeclarationType, SelectedType>;
    }
}

// A base declaration can match a converted pointer, but only an exact
// constant match rules out a template with the same signature in the derived class.
template <auto Constant, class Pointer, auto... Declarations> consteval bool may_name_ordinary_method(bool allow_owner_conversion = true) {
    if constexpr (std::is_same_v<decltype(Constant), std::nullptr_t>) {
        using Selected = decltype(method_key(std::declval<Pointer>()));
        return (std::is_convertible_v<decltype(method_key(Declarations)), Selected> || ...);
    } else {
        return (may_name_constant_method<Constant, Declarations>(allow_owner_conversion) || ...);
    }
}

// A base declaration can also be named by a pointer cast to the derived class.
template <auto Constant, auto Declaration, class MethodPtr> bool matches_method(MethodPtr method) {
    using Pointer  = decltype(method_key(method));
    using Declared = decltype(method_key(Declaration));
    if constexpr (std::is_convertible_v<Declared, Pointer>) {
#if defined(_MSC_VER)
        // Keep exact matching consistent with compile-time candidate pruning.
        if constexpr (!std::is_same_v<decltype(Constant), std::nullptr_t> && std::is_same_v<Declared, Pointer>) {
            return may_name_constant_method<Constant, Declaration>(false);
        }
#endif
        return method_key(method) == static_cast<Pointer>(method_key(Declaration));
    } else {
        return false;
    }
}

// Selects the member of an overload set by its function type and yields the
// pointer typed on the class that declares it. Generated mocks name inherited
// methods this way: a base-to-derived member-pointer conversion is not
// accepted as a template argument by every compiler.
template <class Function> struct DeclaredMethod {
    template <class Class> static constexpr auto select(Function Class::*method) noexcept -> Function Class::* { return method; }
};

struct MethodIdentityHash {
    std::size_t operator()(const MethodIdentity &id) const noexcept { return id.hash; }
};

template <typename Lhs, typename Rhs> inline constexpr bool same_v = std::is_same_v<Lhs, Rhs>;

inline auto mock_failure_message(std::string message, const std::source_location &location) -> std::string {
    if (location.line() != 0)
        message += fmt::format(" (expectation at {})", ::gentest::detail::loc_to_string(location));
    return message;
}

inline void record_mock_failure(std::string message, const std::source_location &location = {}) {
    ::gentest::detail::record_failure(mock_failure_message(std::move(message), location), location);
}

inline void reject_method_pointer(std::string_view target) {
    record_mock_failure(fmt::format("gentest::mock<{}> does not intercept this method or cannot identify the selected overload", target),
                        ::gentest::detail::mock_configuration_location_storage());
}

struct ExpectationBase {
    virtual ~ExpectationBase()                                = default;
    virtual void         verify(std::string_view method_name) = 0;
    bool                 already_verified                     = false;
    std::source_location location{};
    // TypeToken of the R(Args...) the expectation was created for; dispatch
    // checks it before downcasting.
    std::string_view signature;
};

template <typename Signature> struct Expectation;

template <typename T> inline std::string to_string_fallback(const T &v) {
    if constexpr (std::is_function_v<std::remove_pointer_t<T>> && ::gentest::detail::ValueFormattable<T>) {
        return ::gentest::detail::format_printable_value(v, false);
    } else {
        return ::gentest::format_value(v);
    }
}

using ::gentest::detail::matching::ArgPredicate;
using ::gentest::detail::matching::to_arg_predicate;

// Narrow-string parameters and expected values compare by content.
template <typename T>
concept TextParameter =
    std::is_same_v<T, std::string> || std::is_same_v<T, std::string_view> || std::is_same_v<T, const char *> || std::is_same_v<T, char *>;
template <typename T>
concept TextValue = !std::is_null_pointer_v<T> && std::is_convertible_v<const T &, std::string_view>;

template <typename T> std::optional<std::string_view> text_of(const T &value) {
    if constexpr (std::is_pointer_v<T>) {
        if (value == nullptr)
            return std::nullopt;
    }
    return std::string_view(value);
}

template <typename T>
concept CharacterType =
#if defined(__cpp_char8_t)
    std::is_same_v<T, char8_t> ||
#endif
    std::is_same_v<T, char> || std::is_same_v<T, wchar_t> || std::is_same_v<T, char16_t> || std::is_same_v<T, char32_t>;

// Values that refer to text in somebody else's storage: character pointers and string views.
template <typename T>
inline constexpr bool borrowed_text = std::is_pointer_v<T> && CharacterType<std::remove_cv_t<std::remove_pointer_t<T>>>;
template <typename Char, typename Traits> inline constexpr bool borrowed_text<std::basic_string_view<Char, Traits>> = true;

inline std::string describe_text(const std::optional<std::string_view> &text) {
    return text ? to_string_fallback(*text) : std::string("nullptr");
}

template <typename Param, typename Value>
concept EqualityComparableWithValue = requires(const Param &actual, const Value &expected) {
    { actual == expected } -> std::convertible_to<bool>;
};

// Holds a `.with(...)` value for the copyable std::function callbacks of an
// ArgPredicate; move-only values are shared between the copies.
template <typename T> struct ExpectedValue {
    T        value;
    const T &get() const noexcept { return value; }
};
template <typename T>
    requires(!std::is_copy_constructible_v<T>)
struct ExpectedValue<T> {
    std::shared_ptr<const T> value;
    const T                 &get() const noexcept { return *value; }
};
template <typename T, typename X> ExpectedValue<T> make_expected_value(X &&value) {
    if constexpr (std::is_copy_constructible_v<T>) {
        return ExpectedValue<T>{T(std::forward<X>(value))};
    } else {
        return ExpectedValue<T>{std::make_shared<const T>(std::forward<X>(value))};
    }
}

template <typename Param, typename Stored> ArgPredicate<Param> expected_value_predicate(const ExpectedValue<Stored> &expected) {
    ArgPredicate<Param> out;
    out.test     = [expected](const Param &actual) -> bool { return actual == expected.get(); };
    out.describe = [expected](const Param &actual) {
        return fmt::format("expected {}, got {}", to_string_fallback(expected.get()), to_string_fallback(actual));
    };
    return out;
}

// The value can be converted to the parameter type and compared as such.
template <typename Param, typename X>
concept ConvertsToParameter = std::is_constructible_v<Param, X> && EqualityComparableWithValue<Param, Param>;
// The caller's decayed value can be kept and compared to the parameter.
template <typename Param, typename X>
concept StoresCallerValue = EqualityComparableWithValue<Param, std::decay_t<X>> && std::is_constructible_v<std::decay_t<X>, X>;

// Copy borrowed text only for types known to own their contents.
template <class T> inline constexpr bool                                owns_text = std::is_same_v<T, std::filesystem::path>;
template <class C, class Traits, class Allocator> inline constexpr bool owns_text<std::basic_string<C, Traits, Allocator>> = true;
template <class T> inline constexpr bool                                owns_text<std::optional<T>>                        = owns_text<T>;

template <class T> inline constexpr bool          smart_pointer                        = false;
template <class T, class D> inline constexpr bool smart_pointer<std::unique_ptr<T, D>> = true;
template <class T> inline constexpr bool          smart_pointer<std::shared_ptr<T>>    = true;

// For floating-point inputs, check bounds before casting. The limit is a
// power of two and therefore exact, which the largest 64-bit integer is not.
template <typename To, typename From> bool can_convert_number([[maybe_unused]] From value) {
    if constexpr (std::is_integral_v<From> && std::is_signed_v<From> && std::is_unsigned_v<To>) {
        // A round trip alone preserves the bits of -1 even when it changes the value.
        return value >= 0;
    } else if constexpr (std::is_floating_point_v<From> && std::is_integral_v<To>) {
        const From limit = std::ldexp(From{1}, std::numeric_limits<To>::digits);
        return value < limit && value >= (std::is_signed_v<To> ? -limit : From{0});
    } else {
        return true;
    }
}

// Converting an expected number must preserve its value, except for rounding
// between floating-point types: `.with(0.1)` matches a float argument of 0.1F.
template <typename Param, typename Value> bool holds_value([[maybe_unused]] const Value &value) {
    if constexpr (std::is_enum_v<Value>) {
        return holds_value<Param>(static_cast<std::underlying_type_t<Value>>(value));
    } else if constexpr (std::is_floating_point_v<Param> && std::is_floating_point_v<Value>) {
        // A finite expectation must not become an infinity during conversion.
        return !std::isfinite(value) || (value >= std::numeric_limits<Param>::lowest() && value <= (std::numeric_limits<Param>::max)());
    } else if constexpr (std::is_arithmetic_v<Param> && std::is_arithmetic_v<Value>) {
        if (!can_convert_number<Param>(value))
            return false;
        const auto converted = static_cast<Param>(value);
        return can_convert_number<Value>(converted) && static_cast<Value>(converted) == value;
    } else {
        return true;
    }
}

// Builds the matcher for one `.with(value)` argument. Equality is only
// required here, so methods whose parameters cannot be compared can still be
// mocked. The caller's value is stored (decayed) unless converting it to the
// parameter type is the only way to compare or is safer: a scalar cannot dangle
// and an owning parameter type copies text that the caller only lends.
template <typename Param, typename X> ArgPredicate<Param> expected_argument(X &&value) {
    using Value = std::decay_t<X>;

    // A user-defined converting constructor may take ownership of the pointer.
    static_assert(!(std::is_pointer_v<Value> && std::is_class_v<Param> && std::is_constructible_v<Param, X> &&
                    !std::is_trivially_destructible_v<Param> && !smart_pointer<Param> && !owns_text<Param>),
                  "with(): pass an explicit parameter object or use where() to compare a borrowed pointer");

    if constexpr (TextParameter<Param> && TextValue<Value>) {
        const std::decay_t<X>     &source = value;
        const auto                 view   = text_of(source);
        std::optional<std::string> expected;
        if (view)
            expected.emplace(*view);
        ArgPredicate<Param> out;
        out.test = [expected](const Param &actual) -> bool {
            const auto text = text_of(actual);
            return expected.has_value() == text.has_value() && (!text || *text == std::string_view(*expected));
        };
        out.describe = [expected](const Param &actual) {
            return fmt::format("expected {}, got {}", describe_text(expected ? std::optional<std::string_view>(*expected) : std::nullopt),
                               describe_text(text_of(actual)));
        };
        return out;
    } else if constexpr (smart_pointer<Param> && std::is_pointer_v<Value>) {
        // Converting to a smart pointer would adopt an object that the caller still owns.
        const Value         expected = value;
        ArgPredicate<Param> out;
        out.test     = [expected](const Param &actual) -> bool { return actual.get() == expected; };
        out.describe = [expected](const Param &actual) {
            return fmt::format("expected {}, got {}", ::gentest::detail::format_address(expected),
                               ::gentest::detail::format_address(actual.get()));
        };
        return out;
    } else if constexpr (ConvertsToParameter<Param, X> && (std::is_same_v<Value, Param> || std::is_scalar_v<Param> ||
                                                           (borrowed_text<Value> && owns_text<Param>) || !StoresCallerValue<Param, X>)) {
        if constexpr (std::is_arithmetic_v<Param>) {
            if (!holds_value<Param>(value)) {
                // set_expected() reports the value. No argument can equal it.
                ArgPredicate<Param> out;
                out.test     = [](const Param &) { return false; };
                out.describe = [expected = to_string_fallback(value)](const Param &actual) {
                    return fmt::format("expected {}, got {}", expected, to_string_fallback(actual));
                };
                return out;
            }
        }
        return expected_value_predicate<Param, Param>(make_expected_value<Param>(std::forward<X>(value)));
    } else if constexpr (StoresCallerValue<Param, X>) {
        return expected_value_predicate<Param, Value>(make_expected_value<Value>(std::forward<X>(value)));
    } else {
        static_assert(StoresCallerValue<Param, X>,
                      "with(): the mocked parameter cannot be compared to this value with ==, or the value cannot be stored; use "
                      "where()/where_call() instead");
        return {};
    }
}

template <std::size_t I = 0, typename PredicateTuple, typename ActualTuple>
bool tuple_args_match_expected(const PredicateTuple &preds, std::string_view method_name, const ActualTuple &actual,
                               const std::source_location &location) {
    if constexpr (I == std::tuple_size_v<std::remove_reference_t<PredicateTuple>>) {
        return true;
    } else {
        const auto &ap = std::get<I>(preds);
        const auto &a  = std::get<I>(actual);
        if (!ap.test(a)) {
            record_mock_failure(fmt::format("argument[{}] mismatch for {}: {}", I, method_name, ap.describe(a)), location);
            return false;
        }
        return tuple_args_match_expected<I + 1>(preds, method_name, actual, location);
    }
}

template <std::size_t I = 0, typename PredicateTuple, typename ActualTuple>
bool tuple_args_match_predicates(const PredicateTuple &preds, std::string_view method_name, const ActualTuple &actual,
                                 const std::source_location &location) {
    if constexpr (I == std::tuple_size_v<std::remove_reference_t<PredicateTuple>>) {
        return true;
    } else {
        const auto &ap = std::get<I>(preds);
        const auto &a  = std::get<I>(actual);
        if (const auto result = ::gentest::detail::matching::evaluate_predicate(ap, a); !result.matched) {
            const auto &msg = result.explanation;
            record_mock_failure(fmt::format("argument[{}] mismatch for {}: {}", I, method_name, msg), location);
            return false;
        }
        return tuple_args_match_predicates<I + 1>(preds, method_name, actual, location);
    }
}

template <typename TuplePred, typename... A>
bool check_args_equal(const std::optional<TuplePred> &expected, std::string_view method_name, const std::source_location &location,
                      const A &...actual) {
    if (!expected)
        return true;
    const auto actual_tuple = std::forward_as_tuple(actual...);
    return tuple_args_match_expected(*expected, method_name, actual_tuple, location);
}

template <typename TuplePred, typename... A>
bool check_args_by_predicates(const std::optional<TuplePred> &preds, std::string_view method_name, const std::source_location &location,
                              const A &...actual) {
    if (!preds)
        return true;
    const auto actual_tuple = std::forward_as_tuple(actual...);
    return tuple_args_match_predicates(*preds, method_name, actual_tuple, location);
}

inline void verify_calls_or_fail(std::size_t expected, std::size_t observed, std::string_view method_name, bool &already_verified,
                                 const std::source_location &location) {
    if (already_verified)
        return;
    already_verified = true;
    if (observed < expected) {
        auto message = fmt::format("expected {} call(s) to {} but observed {}", expected, method_name, observed);
        ::gentest::detail::record_missing_mock_call(mock_failure_message(std::move(message), location), location);
    }
}

// A call must produce a value but nothing can: the method returns a reference
// or a type that cannot be value-initialized and no action supplies it. The
// failure recorded so far would be lost with the process, so print it first.
[[noreturn]] inline void terminate_without_result(std::string_view method_name, std::string_view cause, bool returns_reference,
                                                  const std::source_location &location) {
    std::string message = fmt::format("gentest: {} {}, and no result can be produced: the method returns {}; configure {} or invokes()",
                                      cause, method_name, returns_reference ? "a reference" : "a type that is not default-constructible",
                                      returns_reference ? "returns_ref()" : "returns()");
    if (location.line() != 0)
        message += fmt::format(" (expectation at {})", ::gentest::detail::loc_to_string(location));
    fmt::print(stderr, "{}; terminating\n", message);
    (void)std::fflush(stderr);
    std::terminate();
}

template <typename R>
concept ValueInitializableResult = requires { R{}; };

template <typename R> R default_result(std::string_view method_name, std::string_view cause, const std::source_location &location) {
    if constexpr (std::is_void_v<R>) {
        (void)method_name;
        (void)cause;
        (void)location;
    } else if constexpr (!std::is_reference_v<R> && ValueInitializableResult<R>) {
        (void)method_name;
        (void)cause;
        (void)location;
        return R{};
    } else {
        terminate_without_result(method_name, cause, std::is_reference_v<R>, location);
    }
}

template <typename... Args> struct ExpectationCommon : ExpectationBase {
    using ArgPredicates = std::tuple<ArgPredicate<std::decay_t<Args>>...>;

    std::size_t expected_calls = 1;
    std::size_t observed_calls = 0;
    bool        allow_excess   = false;
    // `.with(...)` values and `.where(...)` matchers are both stored
    // type-erased per argument, so mocking a method never requires its
    // parameters to be copyable, comparable, or even complete objects.
    std::optional<ArgPredicates>                       expected_args;
    std::optional<ArgPredicates>                       arg_predicates;
    std::function<bool(const std::decay_t<Args> &...)> call_predicate;
    std::shared_ptr<std::atomic<bool>>                 runtime_started;
    // Configure expectations before worker threads start. Runtime dispatch and
    // verification keep queue/counter mutation in InstanceState and never hold
    // this mutex across user actions.
    mutable std::recursive_mutex state_mtx_;

    void verify(std::string_view method_name) override {
        verify_calls_or_fail(expected_calls, observed_calls, method_name, this->already_verified, this->location);
    }

    bool allow_mutation(std::string_view method_name) const {
        if (runtime_started && runtime_started->load(std::memory_order_acquire)) {
            record_mock_failure(
                fmt::format(
                    "Cannot configure mock {} after its first invocation or verification. Configure expectations before using the mock.",
                    method_name),
                this->location);
            return false;
        }
        return true;
    }

    void set_expected_calls(std::string_view method_name, std::size_t expected) {
        std::lock_guard<std::recursive_mutex> lk(state_mtx_);
        if (!allow_mutation(method_name))
            return;
        expected_calls = expected;
    }

    template <typename... X> void set_expected(std::string_view method_name, X &&...values) {
        static_assert(sizeof...(X) == sizeof...(Args), "with() arity must match mocked method");
        std::lock_guard<std::recursive_mutex> lk(state_mtx_);
        if (!allow_mutation(method_name))
            return;
        [[maybe_unused]] std::size_t index = 0;
        (report_unrepresentable<std::decay_t<Args>>(method_name, index++, values), ...);
        expected_args = ArgPredicates(expected_argument<std::decay_t<Args>>(std::forward<X>(values))...);
    }

    template <typename Param, typename Value>
    void report_unrepresentable([[maybe_unused]] std::string_view method_name, [[maybe_unused]] std::size_t index,
                                [[maybe_unused]] const Value &value) const {
        if constexpr (std::is_arithmetic_v<Param>) {
            if (!holds_value<Param>(value))
                record_mock_failure(
                    fmt::format("argument[{}] of {} cannot hold the expected value {}", index, method_name, to_string_fallback(value)),
                    this->location);
        }
    }

    template <typename... P> void set_predicates(std::string_view method_name, P &&...preds) {
        std::lock_guard<std::recursive_mutex> lk(state_mtx_);
        if (!allow_mutation(method_name))
            return;
        arg_predicates = ArgPredicates(to_arg_predicate<std::decay_t<Args>>(std::forward<P>(preds))...);
    }

    void set_call_predicate(std::string_view method_name, std::function<bool(const std::decay_t<Args> &...)> predicate) {
        std::lock_guard<std::recursive_mutex> lk(state_mtx_);
        if (!allow_mutation(method_name))
            return;
        call_predicate = std::move(predicate);
    }

    void set_allow_excess(std::string_view method_name, bool enabled) {
        std::lock_guard<std::recursive_mutex> lk(state_mtx_);
        if (!allow_mutation(method_name))
            return;
        allow_excess = enabled;
    }

    bool check_args(std::string_view method_name, const std::decay_t<Args> &...actual) {
        std::lock_guard<std::recursive_mutex> lk(state_mtx_);
        if (call_predicate) {
            if (!call_predicate(actual...)) {
                record_mock_failure(fmt::format("call predicate mismatch for {}", method_name), this->location);
                return false;
            }
            return true;
        }
        if (arg_predicates)
            return check_args_by_predicates(arg_predicates, method_name, this->location, actual...);
        return check_args_equal(expected_args, method_name, this->location, actual...);
    }
};

template <typename R, typename... Args> struct Expectation<R(Args...)> : ExpectationCommon<Args...> {
    // Actions receive each argument as the mocked method declares it, so they
    // can write through non-const references and take ownership of by-value
    // or rvalue arguments.
    using Action = std::function<R(Args &&...)>;

    Action action;

    void set_action(std::string_view method_name, Action next_action) {
        std::lock_guard<std::recursive_mutex> lk(this->state_mtx_);
        if (!this->allow_mutation(method_name))
            return;
        action = std::move(next_action);
    }

    // Expectations are frozen before the first dispatch, so the action is
    // invoked in place: a stateful action keeps its state across calls.
    R invoke(std::string_view method_name, Args &&...args) {
        (void)this->check_args(method_name, args...);
        if (action) {
            return action(std::forward<Args>(args)...);
        }
        return default_result<R>(method_name, "no action is configured for", this->location);
    }
};

// Adapts a user callable to an expectation action. The callable is tried with
// the declared argument types first and with const references otherwise.
template <typename R, typename... Args> struct ActionCall {
    template <typename T>
    static constexpr bool direct_reference =
        std::is_reference_v<T> && std::is_convertible_v<std::remove_reference_t<T> *, std::remove_reference_t<R> *>;

    template <typename Arg, typename Member, typename Class> static consteval bool borrows_object(Member Class::*) {
        // A by-value parameter can own the object even in the const-reference fallback.
        using Param = std::tuple_element_t<0, std::tuple<Args...>>;
        if constexpr (!std::is_reference_v<std::unwrap_reference_t<Param>> && !std::is_pointer_v<Param>)
            return false;

        // std::invoke dereferences other receivers, which can produce a temporary.
        using Object = std::remove_cvref_t<Arg>;
        if constexpr (std::is_same_v<Class, Object> || std::is_base_of_v<Class, Object> ||
                      std::is_reference_v<std::unwrap_reference_t<Object>>)
            return true;
        else
            return std::is_reference_v<decltype(*std::declval<Arg>())>;
    }

    template <typename Callable, typename... A> static consteval bool compatible_result() {
        if constexpr (!std::is_invocable_r_v<R, Callable &, A...>) {
            return false;
        } else {
            using Result                   = std::invoke_result_t<Callable &, A...>;
            constexpr bool view_from_owner = borrowed_text<std::remove_cv_t<R>> && owns_text<std::remove_cvref_t<Result>>;

            // A view into a string member needs the receiver to outlive the call, just like a reference.
            using Action = std::remove_cvref_t<std::unwrap_reference_t<Callable>>;
            if constexpr (std::is_member_pointer_v<Action> && (std::is_reference_v<R> || view_from_owner)) {
                using First = std::tuple_element_t<0, std::tuple<A...>>;
                if constexpr (!borrows_object<First>(Action{}))
                    return false;
            }

            // References can bind to the action's result or the object held by a reference_wrapper.
            if constexpr (std::is_reference_v<R>)
                return direct_reference<Result> || direct_reference<std::unwrap_reference_t<std::remove_cvref_t<Result>>>;

            // An owner returned by value expires before the caller receives the view.
            return !view_from_owner || std::is_reference_v<Result>;
        }
    }

    template <typename Callable> static consteval bool accepts() {
        if constexpr (std::is_invocable_v<Callable &, Args...>) {
            return compatible_result<Callable, Args...>();
        } else {
            return compatible_result<Callable, const std::decay_t<Args> &...>();
        }
    }

    template <typename Callable> static R call(Callable &callable, Args &&...args) {
        if constexpr (std::is_invocable_v<Callable &, Args...>) {
            if constexpr (std::is_void_v<R>) {
                (void)std::invoke(callable, std::forward<Args>(args)...);
            } else {
                return std::invoke(callable, std::forward<Args>(args)...);
            }
        } else {
            if constexpr (std::is_void_v<R>) {
                (void)std::invoke(callable, static_cast<const std::decay_t<Args> &>(args)...);
            } else {
                return std::invoke(callable, static_cast<const std::decay_t<Args> &>(args)...);
            }
        }
    }
};

class InstanceState {
  public:
    InstanceState();
    InstanceState(const InstanceState &)            = delete;
    InstanceState &operator=(const InstanceState &) = delete;

    ~InstanceState();

    void set_nice(bool v) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (frozen_) {
            record_mock_failure(
                "Cannot configure mock mode after its first invocation or verification. Configure the mock before using it.",
                ::gentest::detail::mock_configuration_location_storage());
            return;
        }
        nice_mode_ = v;
    }
    bool nice() const {
        std::lock_guard<std::mutex> lk(mtx_);
        return nice_mode_;
    }

    // Called from the generated (implicitly noexcept) mock destructor, so
    // failures are recorded without throwing, including during measured calls.
    void verify_all() {
        ::gentest::detail::DeferredFailureScope deferred;
        std::lock_guard<std::mutex>             lk(mtx_);
        runtime_started_->store(true, std::memory_order_release);
        frozen_ = true;
        for (auto &[_, entry] : methods_) {
            for (auto &expectation : entry.expectations) {
                expectation->verify(entry.method_name);
            }
        }
    }

    template <typename MethodPtr> MethodIdentity identify(MethodPtr ptr) { return MethodIdentity::from(method_key(ptr)); }

    template <typename R, typename... Args>
    std::shared_ptr<Expectation<R(Args...)>> push_expectation(const MethodIdentity &id, std::string method_name) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (frozen_) {
            record_mock_failure(
                fmt::format(
                    "Cannot configure mock {} after its first invocation or verification. Configure expectations before using the mock.",
                    method_name),
                ::gentest::detail::mock_configuration_location_storage());
            return {};
        }
        auto &entry = methods_[id];
        if (entry.method_name.empty())
            entry.method_name = std::move(method_name);
        auto expectation             = std::make_shared<Expectation<R(Args...)>>();
        expectation->signature       = TypeToken<R(Args...)>::text;
        expectation->runtime_started = runtime_started_;
        expectation->location        = ::gentest::detail::mock_configuration_location_storage();
        entry.expectations.push_back(expectation);
        return expectation;
    }

    template <typename R, typename... Args> R dispatch(const MethodIdentity &id, std::string_view method_name, Args &&...args) {
        return dispatch_with_fallback<R, Args...>(id, id, method_name, std::forward<Args>(args)...);
    }

    // Record framework mismatches for the measured executor before returning through a noexcept override.
    template <typename R, typename... Args>
    R dispatch_deferred(const MethodIdentity &id, const MethodIdentity &fallback_id, std::string_view method_name, Args &&...args) {
        ::gentest::detail::DeferredFailureScope deferred;
        return dispatch_with_fallback<R, Args...>(id, fallback_id, method_name, std::forward<Args>(args)...);
    }

    template <typename R, typename... Args>
    R dispatch_with_fallback(const MethodIdentity &id, const MethodIdentity &fallback_id, std::string_view method_name, Args &&...args) {
        using ExpectationT                    = Expectation<R(Args...)>;
        bool                 nice_mode        = false;
        bool                 unexpected       = false;
        bool                 has_expectations = false;
        bool                 foreign          = false;
        ExpectationT        *expectation      = nullptr;
        std::source_location last_expectation_location;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            runtime_started_->store(true, std::memory_order_release);
            frozen_                         = true;
            const auto try_take_expectation = [&](const MethodIdentity &candidate) -> bool {
                auto it = methods_.find(candidate);
                if (it != methods_.end() && !it->second.expectations.empty()) {
                    has_expectations          = true;
                    last_expectation_location = it->second.expectations.back()->location;
                }
                if (it == methods_.end() || it->second.next_expectation >= it->second.expectations.size()) {
                    return false;
                }
                // Reuse the stored expectation object directly. Once a mock is
                // frozen, the owning deque keeps entries alive for the rest of
                // the mock lifetime, so a raw pointer avoids fragile shared_ptr
                // copy/assignment emission in downstream module consumers.
                ExpectationBase *const candidate_expectation = it->second.expectations[it->second.next_expectation].get();
                // The cast below is only valid for an expectation created for
                // this exact signature.
                if (!same_token(candidate_expectation->signature, TypeToken<R(Args...)>::text)) {
                    foreign                   = true;
                    last_expectation_location = candidate_expectation->location;
                    return false;
                }
                expectation = static_cast<ExpectationT *>(candidate_expectation);
                unexpected  = !expectation->allow_excess && expectation->observed_calls >= expectation->expected_calls;
                ++expectation->observed_calls;
                if (!expectation->allow_excess && expectation->observed_calls >= expectation->expected_calls) {
                    ++it->second.next_expectation;
                }
                return true;
            };

            const bool matched = try_take_expectation(id) || (!(fallback_id == id) && try_take_expectation(fallback_id));
            // Nice mode only relaxes methods without expectations. Calls beyond
            // exhausted expectations fail as in strict mode.
            if (!matched && !has_expectations) {
                nice_mode = nice_mode_;
            }
        }

        if (!expectation) {
            if (foreign) {
                record_mock_failure(
                    fmt::format("expectation for {} was configured for a different method signature and cannot receive this call",
                                method_name),
                    last_expectation_location);
            } else if (!nice_mode) {
                record_mock_failure(fmt::format("unexpected call to {}", method_name), last_expectation_location);
            }
            return default_result<R>(method_name, nice_mode ? "no expectation is configured for" : "unexpected call to",
                                     last_expectation_location);
        }
        if (unexpected) {
            record_mock_failure(fmt::format("unexpected call to {}", method_name), expectation->location);
        }
        return expectation->invoke(method_name, std::forward<Args>(args)...);
    }

  private:
    struct MethodEntry {
        std::string method_name;
        // Keep a single stable container for both dispatch and verification.
        std::deque<std::shared_ptr<ExpectationBase>> expectations;
        std::size_t                                  next_expectation = 0;
    };

    mutable std::mutex                                                  mtx_;
    std::unordered_map<MethodIdentity, MethodEntry, MethodIdentityHash> methods_;
    std::shared_ptr<std::atomic<bool>>                                  runtime_started_ = std::make_shared<std::atomic<bool>>(false);
    bool                                                                nice_mode_       = false;
    bool                                                                frozen_          = false;
};

// Keep these out-of-class so GCC module consumers emit concrete special-member
// definitions for imported mocks instead of referencing a missing defaulted
// constructor symbol from downstream package builds.
inline InstanceState::InstanceState()  = default;
inline InstanceState::~InstanceState() = default;

// Standard containers can declare a copy constructor even when their elements cannot be copied.
template <typename T> consteval bool repeatable_result() {
    if constexpr (requires {
                      typename T::allocator_type;
                      typename T::value_type;
                  }) {
        if constexpr (!std::is_same_v<T, typename T::value_type>)
            return std::is_copy_constructible_v<T> && repeatable_result<typename T::value_type>();
    }
    return std::is_copy_constructible_v<T>;
}

// Text that `returns(...)` must copy into the result type up front, because its
// storage can change or go away before the call. A result that is itself a view
// or a pointer keeps referring to the caller's text.
template <typename Value, typename Result>
inline constexpr bool copies_borrowed_text = borrowed_text<Value> && owns_text<Result> && std::is_convertible_v<const Value &, Result>;

template <typename Signature> class ExpectationHandle;

template <typename R, typename... Args> class ExpectationHandle<R(Args...)> {
  public:
    ExpectationHandle() = default;
    ExpectationHandle(std::shared_ptr<Expectation<R(Args...)>> expectation, std::string name)
        : expectation_(std::move(expectation)), method_name_(std::move(name)) {}

    ExpectationHandle(ExpectationHandle &&other) noexcept            = default;
    ExpectationHandle &operator=(ExpectationHandle &&other) noexcept = default;

    ExpectationHandle(const ExpectationHandle &)            = delete;
    ExpectationHandle &operator=(const ExpectationHandle &) = delete;

    ~ExpectationHandle() = default;

    ExpectationHandle &times(std::size_t expected) {
        require_configurable();
        if (expectation_)
            expectation_->set_expected_calls(method_name_, expected);
        return *this;
    }

    template <typename Callable>
        requires(ActionCall<R, Args...>::template accepts<std::decay_t<Callable>>())
    ExpectationHandle &invokes(Callable &&callable) {
        require_configurable();
        if (expectation_) {
            using Fn = std::decay_t<Callable>;
            if constexpr (std::is_copy_constructible_v<Fn>) {
                expectation_->set_action(method_name_, [fn = Fn(std::forward<Callable>(callable))](Args &&...a) mutable -> R {
                    return ActionCall<R, Args...>::call(fn, std::forward<Args>(a)...);
                });
            } else {
                // std::function needs a copyable target; share the move-only callable.
                expectation_->set_action(method_name_, [fn = std::make_shared<Fn>(std::forward<Callable>(callable))](Args &&...a) -> R {
                    return ActionCall<R, Args...>::call(*fn, std::forward<Args>(a)...);
                });
            }
        }
        return *this;
    }

    template <typename... X> ExpectationHandle &with(X &&...expected) {
        require_configurable();
        if (expectation_) {
            expectation_->set_expected(method_name_, std::forward<X>(expected)...);
        }
        return *this;
    }

    template <typename... P> ExpectationHandle &where_args(P &&...predicates) {
        static_assert(sizeof...(P) == sizeof...(Args), "where_args arity must match mocked method");
        require_configurable();
        if (expectation_) {
            expectation_->set_predicates(method_name_, std::forward<P>(predicates)...);
        }
        return *this;
    }

    // Convenience alias to mirror common matcher API naming
    template <typename... P> ExpectationHandle &where(P &&...predicates) { return where_args(std::forward<P>(predicates)...); }

    template <typename Callable> ExpectationHandle &where_call(Callable &&call_pred) {
        require_configurable();
        if (expectation_) {
            expectation_->set_call_predicate(method_name_,
                                             std::function<bool(const std::decay_t<Args> &...)>(std::forward<Callable>(call_pred)));
        }
        return *this;
    }

    template <typename Value> ExpectationHandle &returns(Value &&value) {
        require_configurable();
        if constexpr (std::is_void_v<R>) {
            static_assert(!std::is_void_v<R>, "returns() is not available for void-returning methods");
        } else if constexpr (std::is_reference_v<R>) {
            static_assert(!std::is_reference_v<R>, "returns() is not available for reference-returning methods; use returns_ref()");
        } else {
            using Result = std::remove_cv_t<R>;
            using Stored = std::conditional_t<copies_borrowed_text<std::decay_t<Value>, Result>, Result, std::decay_t<Value>>;
            if constexpr (repeatable_result<Stored>() && std::is_convertible_v<const Stored &, R>) {
                if (expectation_) {
                    expectation_->set_action(method_name_, [captured = Stored(std::forward<Value>(value))](Args &&...a) -> R {
                        (void)sizeof...(a);
                        return captured;
                    });
                }
            } else {
                // A move-only result is handed to the first call that returns it.
                static_assert(std::is_convertible_v<Stored &&, R>, "returns(): the value is not convertible to the method's return type");
                if (expectation_) {
                    expectation_->set_action(method_name_,
                                             [captured = std::make_shared<Stored>(std::forward<Value>(value))](Args &&...a) -> R {
                                                 (void)sizeof...(a);
                                                 return std::move(*captured);
                                             });
                }
            }
        }
        return *this;
    }

    // The leading pack forces deduction of Value even with explicit template arguments.
    // Test pointer compatibility so no temporary is created by a conversion.
    template <auto... Explicit, typename Value>
        requires(sizeof...(Explicit) == 0 && std::is_lvalue_reference_v<R> && std::is_convertible_v<Value *, std::remove_reference_t<R> *>)
    ExpectationHandle &returns_ref(Value &value) {
        require_configurable();
        if (expectation_) {
            auto *ptr = std::addressof(value);
            expectation_->set_action(method_name_, [ptr](Args &&...) -> R { return *ptr; });
        }
        return *this;
    }

    ExpectationHandle &allow_more(bool enabled = true) {
        require_configurable();
        if (expectation_)
            expectation_->set_allow_excess(method_name_, enabled);
        return *this;
    }

  private:
    static void require_configurable() { ::gentest::detail::require_not_adopted_context("mock expectation configured"); }

    std::shared_ptr<Expectation<R(Args...)>> expectation_;
    std::string                              method_name_;
};

template <typename R, typename... Args> struct MethodTraits<R(Args...)> {
    using Return    = R;
    using Signature = R(Args...);
};

template <typename R, typename... Args> struct MethodTraits<R (*)(Args...)> : MethodTraits<R(Args...)> {};
template <typename R, typename... Args> struct MethodTraits<R (*)(Args...) noexcept> : MethodTraits<R(Args...)> {
    using ThrowingPointer = R (*)(Args...);
};

template <typename Class, typename R, typename... Args> struct MethodTraits<R (Class::*)(Args...)> : MethodTraits<R(Args...)> {};

template <typename Class, typename R, typename... Args> struct MethodTraits<R (Class::*)(Args...) noexcept> : MethodTraits<R(Args...)> {
    using ThrowingPointer = R (Class::*)(Args...);
};

template <typename Class, typename R, typename... Args> struct MethodTraits<R (Class::*)(Args...) const> : MethodTraits<R(Args...)> {};

template <typename Class, typename R, typename... Args>
struct MethodTraits<R (Class::*)(Args...) const noexcept> : MethodTraits<R(Args...)> {
    using ThrowingPointer = R (Class::*)(Args...) const;
};

template <typename Class, typename R, typename... Args> struct MethodTraits<R (Class::*)(Args...) volatile> : MethodTraits<R(Args...)> {};

template <typename Class, typename R, typename... Args>
struct MethodTraits<R (Class::*)(Args...) volatile noexcept> : MethodTraits<R(Args...)> {};

template <typename Class, typename R, typename... Args>
struct MethodTraits<R (Class::*)(Args...) const volatile> : MethodTraits<R(Args...)> {};

template <typename Class, typename R, typename... Args>
struct MethodTraits<R (Class::*)(Args...) const volatile noexcept> : MethodTraits<R(Args...)> {};

template <typename Class, typename R, typename... Args> struct MethodTraits<R (Class::*)(Args...) &> : MethodTraits<R(Args...)> {};
template <typename Class, typename R, typename... Args> struct MethodTraits<R (Class::*)(Args...) & noexcept> : MethodTraits<R(Args...)> {
    using ThrowingPointer = R (Class::*)(Args...) &;
};
template <typename Class, typename R, typename... Args> struct MethodTraits<R (Class::*)(Args...) const &> : MethodTraits<R(Args...)> {};
template <typename Class, typename R, typename... Args>
struct MethodTraits<R (Class::*)(Args...) const & noexcept> : MethodTraits<R(Args...)> {
    using ThrowingPointer = R (Class::*)(Args...) const &;
};
template <typename Class, typename R, typename... Args> struct MethodTraits<R (Class::*)(Args...) volatile &> : MethodTraits<R(Args...)> {};
template <typename Class, typename R, typename... Args>
struct MethodTraits<R (Class::*)(Args...) volatile & noexcept> : MethodTraits<R(Args...)> {};
template <typename Class, typename R, typename... Args>
struct MethodTraits<R (Class::*)(Args...) const volatile &> : MethodTraits<R(Args...)> {};
template <typename Class, typename R, typename... Args>
struct MethodTraits<R (Class::*)(Args...) const volatile & noexcept> : MethodTraits<R(Args...)> {};

template <typename Class, typename R, typename... Args> struct MethodTraits<R (Class::*)(Args...) &&> : MethodTraits<R(Args...)> {};
template <typename Class, typename R, typename... Args> struct MethodTraits<R (Class::*)(Args...) && noexcept> : MethodTraits<R(Args...)> {
    using ThrowingPointer = R (Class::*)(Args...) &&;
};
template <typename Class, typename R, typename... Args> struct MethodTraits<R (Class::*)(Args...) const &&> : MethodTraits<R(Args...)> {};
template <typename Class, typename R, typename... Args>
struct MethodTraits<R (Class::*)(Args...) const && noexcept> : MethodTraits<R(Args...)> {
    using ThrowingPointer = R (Class::*)(Args...) const &&;
};
template <typename Class, typename R, typename... Args>
struct MethodTraits<R (Class::*)(Args...) volatile &&> : MethodTraits<R(Args...)> {};
template <typename Class, typename R, typename... Args>
struct MethodTraits<R (Class::*)(Args...) volatile && noexcept> : MethodTraits<R(Args...)> {};
template <typename Class, typename R, typename... Args>
struct MethodTraits<R (Class::*)(Args...) const volatile &&> : MethodTraits<R(Args...)> {};
template <typename Class, typename R, typename... Args>
struct MethodTraits<R (Class::*)(Args...) const volatile && noexcept> : MethodTraits<R(Args...)> {};

} // namespace detail::mocking

namespace detail::mocking {
// Helper to push expectations from a function signature type R(Args...).
template <typename Sig> struct ExpectationPusher;
template <typename R, typename... Args> struct ExpectationPusher<R(Args...)> {
    static std::shared_ptr<Expectation<R(Args...)>> push(InstanceState &st, const MethodIdentity &id, std::string name) {
        return st.template push_expectation<R, Args...>(id, std::move(name));
    }
};
} // namespace detail::mocking

namespace detail {

template <class Mock> struct MockAccess {
#ifndef GENTEST_CODEGEN
    static_assert(sizeof(Mock) == 0, "gentest::mock<T> specialization missing generated accessors");
#else
    template <auto Constant = nullptr, class MethodPtr> static auto expect(Mock &, MethodPtr, std::string_view method_name = {}) {
        using Signature = typename mocking::MethodTraits<MethodPtr>::Signature;
        return mocking::ExpectationHandle<Signature>{{}, std::string(method_name)};
    }
    static void set_nice(Mock &, bool) {}
#endif
};

} // namespace detail

template <class Mock, class MethodPtr>
    requires requires { typename detail::mocking::MethodTraits<MethodPtr>::Signature; }
auto expect(Mock &instance, MethodPtr method, const std::source_location &location = std::source_location::current()) {
    ::gentest::detail::require_not_adopted_context("mock expectation configured");
    ::gentest::detail::MockConfigurationLocationScope source(location);
    return detail::MockAccess<std::remove_cvref_t<Mock>>::expect(instance, method);
}

// Include the pointer type in the mangled name. GCC can otherwise emit the
// same symbol for a method selected both with and without noexcept.
template <auto Method, class Mock, class Exact = decltype(Method)>
auto expect(Mock &instance, std::string_view method_name, const std::source_location &location = std::source_location::current()) {
    ::gentest::detail::require_not_adopted_context("mock expectation configured");
    ::gentest::detail::MockConfigurationLocationScope source(location);
    return detail::MockAccess<std::remove_cvref_t<Mock>>::template expect<Method>(instance, Method, method_name);
}

template <class Mock>
void make_nice(Mock &instance, bool v = true, const std::source_location &location = std::source_location::current()) {
    ::gentest::detail::require_not_adopted_context("mock mode configured");
    ::gentest::detail::MockConfigurationLocationScope source(location);
    detail::MockAccess<std::remove_cvref_t<Mock>>::set_nice(instance, v);
}
template <class Mock> void make_strict(Mock &instance, const std::source_location &location = std::source_location::current()) {
    ::gentest::detail::require_not_adopted_context("mock mode configured");
    ::gentest::detail::MockConfigurationLocationScope source(location);
    detail::MockAccess<std::remove_cvref_t<Mock>>::set_nice(instance, false);
}

namespace detail::mocking {
// Public names yield method pointers directly. A generated protected name
// holds the pointer selected by the derived access helper.
template <auto Method> struct ProtectedOperator {
    using gentest_protected_operator_tag = void;
    static constexpr auto method         = Method;
};

template <class Method> constexpr auto method_pointer_value(Method method) {
    // Unwrap const and reference-qualified operators.
    if constexpr (requires { typename MethodTraits<Method>::Return::gentest_protected_operator_tag; }) {
        return MethodTraits<Method>::Return::method;
    } else {
        return method;
    }
}
template <class Method> constexpr auto method_pointer_value(const Method *method) { return *method; }

template <class Owner, class Return, class... Args> constexpr auto method_pointer_value(Return (Owner::*method)(Args...)) {
    if constexpr (requires {
                      typename Return::gentest_protected_operator_tag;
                      Return::method;
                  }) {
        return Return::method;
    } else {
        return method;
    }
}

// Deduce the pointer before unwrapping it so an overloaded name stays ambiguous.
template <class Method> constexpr auto method_pointer(Method method) { return method_pointer_value(method); }

// MSVC can bind the wrapper itself when method_pointer(...) appears directly
// in a template argument. Materialize the selected pointer first.
template <class Method, auto Select> inline constexpr Method selected_method = Select();
} // namespace detail::mocking

// Convenience macros to configure expectations with a terse syntax.
// Usage: EXPECT_CALL(mock, method).times(2)...
#ifndef GENTEST_NO_EXPECT_CALL_MACROS
#define GENTEST_DETAIL_METHOD_POINTER(instance, method)                                                                                    \
    ::gentest::detail::mocking::method_pointer(&std::remove_reference_t<decltype(instance)>::GentestTarget::method)
// Deduce the type outside the lambda so ambiguous names fail substitution in requires-expressions.
#define GENTEST_DETAIL_SELECTED_METHOD(instance, method)                                                                                   \
    ::gentest::detail::mocking::selected_method<decltype(GENTEST_DETAIL_METHOD_POINTER(instance, method)),                                 \
                                                [] { return GENTEST_DETAIL_METHOD_POINTER(instance, method); }>
#define EXPECT_CALL(instance, method) (::gentest::expect<GENTEST_DETAIL_SELECTED_METHOD(instance, method)>((instance), #method))
#define ASSERT_CALL(instance, method) EXPECT_CALL(instance, method)
#endif

} // namespace gentest

#ifndef GENTEST_NO_AUTO_MOCK_INCLUDE
#include "gentest/mock_codegen.h"
#endif

#endif // GENTEST_MOCK_FORWARD_ONLY
