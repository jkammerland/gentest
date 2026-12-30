#pragma once

// How a value reaches another process of a gentest::Team. This header takes a value apart
// into numbers, bytes and array sizes. The runtime alone knows how those are encoded.

#include "gentest/detail/runtime_export.h"

#include <array>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace gentest::detail::team {

using Bytes = std::vector<std::byte>;

// Reading a value is recursive, and a type that contains itself can nest without end.
inline constexpr int max_depth = 100;

// One level of a struct or container, while its elements are written or read.
template <class Side> class Level {
  public:
    explicit Level(Side &side) : side_(side) {
        if (++side_.depth_ > max_depth)
            side_.fail();
    }
    ~Level() { --side_.depth_; }
    Level(const Level &)            = delete;
    Level &operator=(const Level &) = delete;

  private:
    Side &side_;
};

class Writer {
  public:
    GENTEST_RUNTIME_API void integer(std::int64_t value);
    GENTEST_RUNTIME_API void natural(std::uint64_t value);
    GENTEST_RUNTIME_API void boolean(bool value);
    GENTEST_RUNTIME_API void real(float value);
    GENTEST_RUNTIME_API void real(double value);
    GENTEST_RUNTIME_API void bytes(std::span<const std::byte> value);
    GENTEST_RUNTIME_API void array(std::size_t size);

    // Whether the value nests no deeper than its receiver can read.
    [[nodiscard]] auto ok() const -> bool { return ok_; }
    void               fail() { ok_ = false; }

    Bytes out;

  private:
    template <class Side> friend class Level;
    int  depth_ = 0;
    bool ok_    = true;
};

// The first mistake sticks. Later reads return empty values, so check finish() before using them.
class Reader {
  public:
    GENTEST_RUNTIME_API explicit Reader(std::span<const std::byte> in);
    GENTEST_RUNTIME_API ~Reader();
    Reader(const Reader &)            = delete;
    Reader &operator=(const Reader &) = delete;

    GENTEST_RUNTIME_API auto integer() -> std::int64_t;
    GENTEST_RUNTIME_API auto natural() -> std::uint64_t;
    GENTEST_RUNTIME_API auto boolean() -> bool;
    GENTEST_RUNTIME_API auto real32() -> float;
    GENTEST_RUNTIME_API auto real64() -> double;
    GENTEST_RUNTIME_API auto bytes() -> Bytes;
    GENTEST_RUNTIME_API auto array() -> std::size_t;

    GENTEST_RUNTIME_API void               fail();
    [[nodiscard]] GENTEST_RUNTIME_API auto ok() const -> bool;
    // Whether every byte was read and every value was valid.
    [[nodiscard]] GENTEST_RUNTIME_API auto finish() const -> bool;

    void expectArray(std::size_t size) {
        if (array() != size)
            fail();
    }

  private:
    template <class Side> friend class Level;
    struct Impl;
    std::unique_ptr<Impl> impl_;
    int                   depth_ = 0;
};

template <class T> struct Wire;

template <class T> auto encode(const T &value) -> Bytes {
    Writer writer;
    Wire<T>::write(writer, value);
    return std::move(writer.out);
}

template <class T> auto decode(std::span<const std::byte> bytes) -> std::optional<T> {
    Reader           reader(bytes);
    std::optional<T> value(Wire<T>::read(reader));
    if (!reader.finish())
        value.reset();
    return value;
}

// The members of a plain struct.

inline constexpr std::size_t max_members = 24;

// Stands in for any member. A reference member needs an lvalue of its own type.
struct AnyValue {
    template <class T> operator T() const;
};
struct AnyReference {
    template <class T> operator T &() const;
};

template <class T, class Probe, std::size_t... I>
concept InitializedByImpl                                                           = requires { T{((void)I, std::declval<Probe>())...}; };
template <class T, class Probe, class Indices> inline constexpr bool initialized_by = false;
template <class T, class Probe, std::size_t... I>
inline constexpr bool initialized_by<T, Probe, std::index_sequence<I...>> = InitializedByImpl<T, Probe, I...>;

// One more than the limit means too many.
template <class T, std::size_t N = max_members + 1> consteval auto memberCount() -> std::size_t {
    using Probe = std::conditional_t<std::is_trivially_copy_constructible_v<T>, AnyReference, AnyValue>;
    if constexpr (N == 0)
        return 0;
    else if constexpr (initialized_by<T, Probe, std::make_index_sequence<N>>)
        return N;
    else
        return memberCount<T, N - 1>();
}

// The types that the members were declared with, so that reference and const members show.
template <class... M> struct MemberTypes {
    static constexpr std::size_t size    = sizeof...(M);
    static constexpr bool        movable = ((!std::is_reference_v<M> && !std::is_const_v<M>) && ...);
};

// Call visit(MemberTypes<...>, members...). A bit-field becomes a temporary that lives as long as the call.
template <class T, class Visit> constexpr auto visitMembers(T &value, Visit visit) {
    constexpr std::size_t count = memberCount<std::remove_const_t<T>>();
    // clang-format off
    if constexpr (count == 1) { auto &[m1] = value; return visit(MemberTypes<decltype(m1)>{}, m1); }
    else if constexpr (count == 2) { auto &[m1, m2] = value; return visit(MemberTypes<decltype(m1), decltype(m2)>{}, m1, m2); }
    else if constexpr (count == 3) { auto &[m1, m2, m3] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3)>{}, m1, m2, m3); }
    else if constexpr (count == 4) { auto &[m1, m2, m3, m4] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4)>{}, m1, m2, m3, m4); }
    else if constexpr (count == 5) { auto &[m1, m2, m3, m4, m5] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5)>{}, m1, m2, m3, m4, m5); }
    else if constexpr (count == 6) { auto &[m1, m2, m3, m4, m5, m6] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6)>{}, m1, m2, m3, m4, m5, m6); }
    else if constexpr (count == 7) { auto &[m1, m2, m3, m4, m5, m6, m7] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7)>{}, m1, m2, m3, m4, m5, m6, m7); }
    else if constexpr (count == 8) { auto &[m1, m2, m3, m4, m5, m6, m7, m8] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7), decltype(m8)>{}, m1, m2, m3, m4, m5, m6, m7, m8); }
    else if constexpr (count == 9) { auto &[m1, m2, m3, m4, m5, m6, m7, m8, m9] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7), decltype(m8), decltype(m9)>{}, m1, m2, m3, m4, m5, m6, m7, m8, m9); }
    else if constexpr (count == 10) { auto &[m1, m2, m3, m4, m5, m6, m7, m8, m9, m10] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7), decltype(m8), decltype(m9), decltype(m10)>{}, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10); }
    else if constexpr (count == 11) { auto &[m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7), decltype(m8), decltype(m9), decltype(m10), decltype(m11)>{}, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11); }
    else if constexpr (count == 12) { auto &[m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7), decltype(m8), decltype(m9), decltype(m10), decltype(m11), decltype(m12)>{}, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12); }
    else if constexpr (count == 13) { auto &[m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7), decltype(m8), decltype(m9), decltype(m10), decltype(m11), decltype(m12), decltype(m13)>{}, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13); }
    else if constexpr (count == 14) { auto &[m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7), decltype(m8), decltype(m9), decltype(m10), decltype(m11), decltype(m12), decltype(m13), decltype(m14)>{}, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14); }
    else if constexpr (count == 15) { auto &[m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7), decltype(m8), decltype(m9), decltype(m10), decltype(m11), decltype(m12), decltype(m13), decltype(m14), decltype(m15)>{}, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15); }
    else if constexpr (count == 16) { auto &[m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7), decltype(m8), decltype(m9), decltype(m10), decltype(m11), decltype(m12), decltype(m13), decltype(m14), decltype(m15), decltype(m16)>{}, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16); }
    else if constexpr (count == 17) { auto &[m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7), decltype(m8), decltype(m9), decltype(m10), decltype(m11), decltype(m12), decltype(m13), decltype(m14), decltype(m15), decltype(m16), decltype(m17)>{}, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17); }
    else if constexpr (count == 18) { auto &[m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7), decltype(m8), decltype(m9), decltype(m10), decltype(m11), decltype(m12), decltype(m13), decltype(m14), decltype(m15), decltype(m16), decltype(m17), decltype(m18)>{}, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18); }
    else if constexpr (count == 19) { auto &[m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7), decltype(m8), decltype(m9), decltype(m10), decltype(m11), decltype(m12), decltype(m13), decltype(m14), decltype(m15), decltype(m16), decltype(m17), decltype(m18), decltype(m19)>{}, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19); }
    else if constexpr (count == 20) { auto &[m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7), decltype(m8), decltype(m9), decltype(m10), decltype(m11), decltype(m12), decltype(m13), decltype(m14), decltype(m15), decltype(m16), decltype(m17), decltype(m18), decltype(m19), decltype(m20)>{}, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20); }
    else if constexpr (count == 21) { auto &[m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7), decltype(m8), decltype(m9), decltype(m10), decltype(m11), decltype(m12), decltype(m13), decltype(m14), decltype(m15), decltype(m16), decltype(m17), decltype(m18), decltype(m19), decltype(m20), decltype(m21)>{}, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21); }
    else if constexpr (count == 22) { auto &[m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21, m22] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7), decltype(m8), decltype(m9), decltype(m10), decltype(m11), decltype(m12), decltype(m13), decltype(m14), decltype(m15), decltype(m16), decltype(m17), decltype(m18), decltype(m19), decltype(m20), decltype(m21), decltype(m22)>{}, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21, m22); }
    else if constexpr (count == 23) { auto &[m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21, m22, m23] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7), decltype(m8), decltype(m9), decltype(m10), decltype(m11), decltype(m12), decltype(m13), decltype(m14), decltype(m15), decltype(m16), decltype(m17), decltype(m18), decltype(m19), decltype(m20), decltype(m21), decltype(m22), decltype(m23)>{}, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21, m22, m23); }
    else if constexpr (count == 24) { auto &[m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21, m22, m23, m24] = value; return visit(MemberTypes<decltype(m1), decltype(m2), decltype(m3), decltype(m4), decltype(m5), decltype(m6), decltype(m7), decltype(m8), decltype(m9), decltype(m10), decltype(m11), decltype(m12), decltype(m13), decltype(m14), decltype(m15), decltype(m16), decltype(m17), decltype(m18), decltype(m19), decltype(m20), decltype(m21), decltype(m22), decltype(m23), decltype(m24)>{}, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21, m22, m23, m24); }
    else return visit(MemberTypes<>{});
    // clang-format on
}

struct MemberTypesOf {
    template <class Types, class... M> constexpr auto operator()(Types types, const M &...) const -> Types { return types; }
};

// Text and buffers of bytes go as one block. A test's text need not be valid UTF-8.
template <class E>
concept Byte = std::same_as<E, std::byte> || (std::integral<E> && sizeof(E) == 1 && !std::same_as<E, bool>);
template <class T> inline constexpr bool    is_block                          = false;
template <class E> inline constexpr bool    is_block<std::vector<E>>          = Byte<E>;
template <class Char> inline constexpr bool is_block<std::basic_string<Char>> = std::is_trivially_copyable_v<Char>;

// The standard containers by name, so that a class with other state can't pass for one.
// A comparator or hash with state would be lost.
template <class T> inline constexpr bool                   is_container                         = false;
template <class E> inline constexpr bool                   is_container<std::vector<E>>         = !Byte<E>;
template <class E> inline constexpr bool                   is_container<std::deque<E>>          = true;
template <class E> inline constexpr bool                   is_container<std::list<E>>           = true;
template <class E, class L> inline constexpr bool          is_container<std::set<E, L>>         = std::is_empty_v<L>;
template <class E, class L> inline constexpr bool          is_container<std::multiset<E, L>>    = std::is_empty_v<L>;
template <class K, class V, class L> inline constexpr bool is_container<std::map<K, V, L>>      = std::is_empty_v<L>;
template <class K, class V, class L> inline constexpr bool is_container<std::multimap<K, V, L>> = std::is_empty_v<L>;
template <class E, class H, class Q>
inline constexpr bool is_container<std::unordered_set<E, H, Q>> = std::is_empty_v<H> && std::is_empty_v<Q>;
template <class K, class V, class H, class Q>
inline constexpr bool is_container<std::unordered_map<K, V, H, Q>> = std::is_empty_v<H> && std::is_empty_v<Q>;
template <class E, class H, class Q>
inline constexpr bool is_container<std::unordered_multiset<E, H, Q>> = std::is_empty_v<H> && std::is_empty_v<Q>;
template <class K, class V, class H, class Q>
inline constexpr bool is_container<std::unordered_multimap<K, V, H, Q>> = std::is_empty_v<H> && std::is_empty_v<Q>;

template <class T> inline constexpr bool                is_std_array                   = false;
template <class E, std::size_t N> inline constexpr bool is_std_array<std::array<E, N>> = true;

template <class T>
concept Block = is_block<T>;
template <class T>
concept Container = is_container<T>;
template <class T>
concept Number = (std::integral<T> && sizeof(T) <= 8) || std::same_as<T, float> || std::same_as<T, double>;
// A struct's own tuple interface can name its members in another order.
template <class T>
concept TupleLike = requires { sizeof(std::tuple_size<T>); };
template <class T>
concept Plain = std::is_aggregate_v<T> && std::is_class_v<T> && !is_std_array<T> && !TupleLike<T>;

template <class T> struct Wire {
    static_assert(sizeof(T) == 0,
                  "gentest: this type can't be sent to another process. Use integers, float, double, enums, std::string, standard "
                  "containers, std::array or a plain struct of these without base classes. Pointers, references and views stay in one "
                  "process.");
};

template <Number T> struct Wire<T> {
    static void write(Writer &writer, T value) {
        if constexpr (std::same_as<T, bool>)
            writer.boolean(value);
        else if constexpr (std::floating_point<T>)
            writer.real(value);
        else if constexpr (std::is_signed_v<T>)
            writer.integer(value);
        else
            writer.natural(value);
    }
    static auto read(Reader &reader) -> T {
        if constexpr (std::same_as<T, bool>)
            return reader.boolean();
        else if constexpr (std::same_as<T, float>)
            return reader.real32();
        else if constexpr (std::same_as<T, double>)
            return reader.real64();
        else if constexpr (std::is_signed_v<T>)
            return fit(reader, reader.integer());
        else
            return fit(reader, reader.natural());
    }

  private:
    template <class V> static auto fit(Reader &reader, V value) -> T {
        if (value >= static_cast<V>((std::numeric_limits<T>::min)()) && value <= static_cast<V>((std::numeric_limits<T>::max)()))
            return static_cast<T>(value);
        reader.fail();
        return T{};
    }
};

template <class T>
    requires std::is_enum_v<T>
struct Wire<T> {
    using Value = std::underlying_type_t<T>;
    static void write(Writer &writer, T value) { Wire<Value>::write(writer, static_cast<Value>(value)); }
    static auto read(Reader &reader) -> T { return static_cast<T>(Wire<Value>::read(reader)); }
};

template <> struct Wire<std::byte> {
    static void write(Writer &writer, std::byte value) { writer.natural(std::to_integer<std::uint64_t>(value)); }
    static auto read(Reader &reader) -> std::byte { return static_cast<std::byte>(Wire<std::uint8_t>::read(reader)); }
};

template <Block T> struct Wire<T> {
    using Element = typename T::value_type;
    static void write(Writer &writer, const T &value) { writer.bytes(std::as_bytes(std::span(value))); }
    static auto read(Reader &reader) -> T {
        auto bytes = reader.bytes();
        if constexpr (std::same_as<T, Bytes>) {
            return bytes;
        } else {
            if (bytes.size() % sizeof(Element) != 0)
                reader.fail();
            T          value(bytes.size() / sizeof(Element), Element{});
            const auto out = std::as_writable_bytes(std::span(value));
            for (std::size_t i = 0; i < out.size(); ++i)
                out[i] = bytes[i];
            return value;
        }
    }
};

template <> struct Wire<std::filesystem::path> {
    using String = std::filesystem::path::string_type;
    static void write(Writer &writer, const std::filesystem::path &value) { Wire<String>::write(writer, value.native()); }
    static auto read(Reader &reader) -> std::filesystem::path { return Wire<String>::read(reader); }
};

template <class Rep, class Period> struct Wire<std::chrono::duration<Rep, Period>> {
    using Duration = std::chrono::duration<Rep, Period>;
    template <class W> static void write(W &writer, const Duration &value) { Wire<Rep>::write(writer, value.count()); }
    static auto                    read(Reader &reader) -> Duration { return Duration(Wire<Rep>::read(reader)); }
};

template <Container C> struct Wire<C> {
    using Element = typename C::value_type;
    template <class W> static void write(W &writer, const C &value) {
        writer.array(value.size());
        const Level level(writer);
        for (auto &&element : value) {
            if (!writer.ok())
                return;
            Wire<Element>::write(writer, element);
        }
    }
    static auto read(Reader &reader) -> C {
        C           value;
        const auto  size = reader.array();
        const Level level(reader);
        for (std::size_t i = 0; i < size && reader.ok(); ++i)
            value.insert(value.end(), Wire<Element>::read(reader));
        if (value.size() != size)
            reader.fail();
        return value;
    }
};

template <class E, std::size_t N> struct Wire<std::array<E, N>> {
    template <class W> static void write(W &writer, const std::array<E, N> &value) {
        writer.array(N);
        const Level level(writer);
        for (const auto &element : value)
            Wire<E>::write(writer, element);
    }
    static auto read(Reader &reader) -> std::array<E, N> {
        reader.expectArray(N);
        const Level level(reader);
        return build(reader, std::make_index_sequence<N>{});
    }

  private:
    template <std::size_t... I> static auto build(Reader &reader, std::index_sequence<I...>) -> std::array<E, N> {
        return {((void)I, Wire<E>::read(reader))...};
    }
};

template <class E> struct Wire<std::optional<E>> {
    template <class W> static void write(W &writer, const std::optional<E> &value) {
        writer.array(value ? 1 : 0);
        const Level level(writer);
        if (value)
            Wire<E>::write(writer, *value);
    }
    static auto read(Reader &reader) -> std::optional<E> {
        const auto  size = reader.array();
        const Level level(reader);
        if (size > 1)
            reader.fail();
        if (size == 0 || !reader.ok())
            return std::nullopt;
        return std::optional<E>(std::in_place, Wire<E>::read(reader));
    }
};

template <class A, class B> struct Wire<std::pair<A, B>> {
    using First = std::remove_const_t<A>; // A map's key.
    template <class W> static void write(W &writer, const std::pair<A, B> &value) {
        writer.array(2);
        const Level level(writer);
        Wire<First>::write(writer, value.first);
        Wire<B>::write(writer, value.second);
    }
    static auto read(Reader &reader) -> std::pair<A, B> {
        reader.expectArray(2);
        const Level level(reader);
        return std::pair<A, B>{Wire<First>::read(reader), Wire<B>::read(reader)};
    }
};

template <class... E> struct Wire<std::tuple<E...>> {
    template <class W> static void write(W &writer, const std::tuple<E...> &value) {
        writer.array(sizeof...(E));
        const Level level(writer);
        std::apply([&](const E &...element) { (Wire<E>::write(writer, element), ...); }, value);
    }
    static auto read(Reader &reader) -> std::tuple<E...> {
        reader.expectArray(sizeof...(E));
        const Level level(reader);
        return std::tuple<E...>{Wire<E>::read(reader)...};
    }
};

// The index travels with the value, so two plain structs need no tag to tell them apart.
template <class... E> struct Wire<std::variant<E...>> {
    using Variant = std::variant<E...>;
    template <class W> static void write(W &writer, const Variant &value) {
        writer.array(2);
        const Level level(writer);
        writer.natural(value.index());
        std::visit([&]<class X>(const X &element) { Wire<X>::write(writer, element); }, value);
    }
    static auto read(Reader &reader) -> Variant {
        reader.expectArray(2);
        const Level level(reader);
        return pick<0>(reader, reader.natural());
    }

  private:
    template <std::size_t I> static auto pick(Reader &reader, std::uint64_t index) -> Variant {
        if (index == I)
            return Variant(std::in_place_index<I>, Wire<std::variant_alternative_t<I, Variant>>::read(reader));
        if constexpr (I + 1 < sizeof...(E)) {
            return pick<I + 1>(reader, index);
        } else {
            reader.fail();
            return Variant(std::in_place_index<0>, Wire<std::variant_alternative_t<0, Variant>>::read(reader));
        }
    }
};

template <> struct Wire<std::monostate> {
    static void write(Writer &writer, std::monostate) { writer.array(0); }
    static auto read(Reader &reader) -> std::monostate {
        reader.expectArray(0);
        return {};
    }
};

// A struct is built from its members as they arrive, so its default member values can't leak in.
template <Plain T> struct Wire<T> {
    static_assert(memberCount<T>() <= max_members, "gentest: a struct that is sent to another process can have up to 24 members");
    static_assert(memberCount<T>() > 0 || std::is_empty_v<T>,
                  "gentest: this struct can't be sent to another process, because one of its members can't be recognized");

    using Types = decltype(visitMembers(std::declval<T &>(), MemberTypesOf{}));
    static_assert(Types::movable, "gentest: a struct with a reference or const member can't be sent to another process");

    template <class W> static void write(W &writer, const T &value) {
        writer.array(Types::size);
        const Level level(writer);
        visitMembers(value,
                     [&](auto, const auto &...member) { (Wire<std::remove_cvref_t<decltype(member)>>::write(writer, member), ...); });
    }
    static auto read(Reader &reader) -> T {
        reader.expectArray(Types::size);
        const Level level(reader);
        return build(reader, Types{});
    }

  private:
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion" // A bit-field gets back a value that it held.
#endif
    // Braces read the members in the order they were written.
    template <class... M> static auto build(Reader &reader, MemberTypes<M...>) -> T { return T{Wire<M>::read(reader)...}; }
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
};

} // namespace gentest::detail::team
