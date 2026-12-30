#pragma once

#include "gentest/async.h"
#include "gentest/detail/runtime_export.h"
#include "gentest/detail/runtime_support.h"
#include "gentest/detail/team_wire.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace gentest {

template <class T = void> class Event;
template <class T> class Channel;
class Barrier;
class Team;

namespace detail::team {

// What an Event, Channel or Barrier holds. A Team makes it and an argument carries it to a process.
struct Handle {
    std::uint32_t id   = 0;
    std::uint32_t team = 0;
};

// Collects which events, channels and barriers a process was given.
class ArgumentWriter : public Writer {
  public:
    std::vector<Handle>      handles;
    std::vector<std::size_t> misfits; // Arguments, counted from 1, whose number their parameter can't hold.
};

struct HandleAccess {
    template <class T> static auto get(const T &object) -> Handle { return object.handle_; }
    template <class T> static auto make(Handle handle) -> T { return T(handle); }
};

template <class T> struct HandleWire {
    template <class W> static void write(W &writer, const T &value) {
        static_assert(std::is_same_v<W, ArgumentWriter>,
                      "gentest: an Event, Channel or Barrier can be an argument of a team function, but can't be sent on");
        const auto handle = HandleAccess::get(value);
        writer.handles.push_back(handle);
        writer.natural(handle.id);
    }
    static auto read(Reader &reader) -> T { return HandleAccess::make<T>({.id = Wire<std::uint32_t>::read(reader)}); }
};
template <class T> struct Wire<Event<T>> : HandleWire<Event<T>> {};
template <class T> struct Wire<Channel<T>> : HandleWire<Channel<T>> {};
template <> struct Wire<Barrier> : HandleWire<Barrier> {};

// Whether this process runs one of a team's functions.
[[nodiscard]] GENTEST_RUNTIME_API auto inTeamProcess() noexcept -> bool;

GENTEST_RUNTIME_API void               setEvent(std::uint32_t id, Bytes value, const std::source_location &loc);
[[nodiscard]] GENTEST_RUNTIME_API auto waitEvent(std::uint32_t id, const std::source_location &loc) -> Bytes;
GENTEST_RUNTIME_API void               sendValue(std::uint32_t id, Bytes value, const std::source_location &loc);
[[nodiscard]] GENTEST_RUNTIME_API auto receiveValue(std::uint32_t id, const std::source_location &loc) -> std::optional<Bytes>;
GENTEST_RUNTIME_API void               closeChannel(std::uint32_t id, const std::source_location &loc);
GENTEST_RUNTIME_API void               arriveAndWait(std::uint32_t id, const std::source_location &loc);

// Report a value that didn't arrive as it was sent, and end the process.
[[noreturn]] GENTEST_RUNTIME_API void rejectValue(const std::source_location &loc);
[[noreturn]] GENTEST_RUNTIME_API void rejectArguments();
// Report a value that nests too deeply to be sent, and end the process.
[[noreturn]] GENTEST_RUNTIME_API void rejectDepth(const std::source_location &loc);

// The test's current failure is not one that xfail() expects.
GENTEST_RUNTIME_API void refuseXfail();

inline void requireTeamProcess(const std::source_location &loc) {
    if (inTeamProcess())
        return;
    refuseXfail();
    fatal_assertion("team",
                    failure_text("team", loc, "events, channels and barriers work only in the functions that were added to the team"), loc,
                    "gentest::Team");
}

template <class T> auto pack(const T &value, const std::source_location &loc) -> Bytes {
    Writer writer;
    Wire<T>::write(writer, value);
    if (!writer.ok())
        rejectDepth(loc);
    return std::move(writer.out);
}
template <class T> auto take(const Bytes &bytes, const std::source_location &loc) -> T {
    auto value = decode<T>(bytes);
    if (!value)
        rejectValue(loc);
    return std::move(*value);
}

// Every function that a team can start is in this table before main() runs. The restarted program finds it at the same index.
using Entry = void (*)(const Bytes &);
GENTEST_RUNTIME_API auto registerFunction(Entry entry, std::string_view text) -> std::size_t;

template <auto Function> constexpr auto functionText() -> std::string_view {
#if defined(_MSC_VER) && !defined(__clang__)
    return __FUNCSIG__;
#else
    return __PRETTY_FUNCTION__;
#endif
}

template <class F> inline constexpr bool    is_team_function                          = false;
template <class... P> inline constexpr bool is_team_function<void (*)(P...)>          = true;
template <class... P> inline constexpr bool is_team_function<void (*)(P...) noexcept> = true;

template <std::integral T> constexpr auto isNegative(T value) -> bool {
    if constexpr (std::is_signed_v<T>)
        return value < T{};
    else
        return false;
}

// Whether an integer parameter can hold a number. A fraction is cut off, as in a call.
template <std::integral P, class A> constexpr auto fits(A value) -> bool {
    if constexpr (std::floating_point<A>) {
        // A may round P's largest value up, but it has the power of two after it. NaN fails both comparisons.
        A end = 1;
        for (int i = 0; i < std::numeric_limits<P>::digits; ++i)
            end *= 2;
        return value < end && (std::is_signed_v<P> ? value + end > A(-1) : value > A(-1));
    } else {
        const auto converted = static_cast<P>(value);
        return static_cast<A>(converted) == value && isNegative(converted) == isNegative(value);
    }
}

// Convert an argument as the call Function(argument) would. A number that an integer parameter can't hold is a mistake.
template <class P, class A> void writeArgument(ArgumentWriter &writer, std::size_t number, A &&argument) {
    using Given = std::remove_cvref_t<A>;
    if constexpr (std::same_as<P, Given>) {
        Wire<P>::write(writer, argument);
    } else if constexpr (std::is_enum_v<Given> && std::is_arithmetic_v<P> && std::is_convertible_v<Given, P>) {
        writeArgument<P>(writer, number, static_cast<std::underlying_type_t<Given>>(argument));
    } else if constexpr (std::integral<P> && std::is_arithmetic_v<Given> && !std::same_as<P, bool> && !std::same_as<Given, bool>) {
        const bool good = fits<P, Given>(argument);
        if (!good)
            writer.misfits.push_back(number);
        Wire<P>::write(writer, good ? static_cast<P>(argument) : P{});
    } else if constexpr (std::floating_point<P> && std::is_arithmetic_v<Given>) {
        Wire<P>::write(writer, static_cast<P>(argument));
    } else {
        const P &value = std::forward<A>(argument);
        Wire<P>::write(writer, value);
    }
}

template <auto Function, class F> struct Call;
template <auto Function, class... P> struct Call<Function, void (*)(P...)> {
    static constexpr std::size_t arity = sizeof...(P);
    // Read by add(), so that naming a function there puts it in the table.
    // NOLINTNEXTLINE(bugprone-throwing-static-initialization,cert-err58-cpp): it only throws without memory.
    static inline const std::size_t index = registerFunction(
        [](const Bytes &bytes) {
            Reader                                reader(bytes);
            std::tuple<std::remove_cvref_t<P>...> arguments{Wire<std::remove_cvref_t<P>>::read(reader)...};
            if (!reader.finish())
                rejectArguments();
            std::apply([](auto &...argument) { Function(static_cast<P &&>(argument)...); }, arguments);
        },
        functionText<Function>());

    template <class... Args> static void write(ArgumentWriter &writer, Args &&...argument) {
        std::size_t number = 0;
        (writeArgument<std::remove_cvref_t<P>>(writer, ++number, std::forward<Args>(argument)), ...);
    }
};
template <auto Function, class... P> struct Call<Function, void (*)(P...) noexcept> : Call<Function, void (*)(P...)> {};

struct State;

} // namespace detail::team

// One value for everyone. It is set once and kept.
template <class T> class Event {
  public:
    void set(const T &value, const std::source_location &loc = std::source_location::current()) const {
        detail::team::requireTeamProcess(loc);
        detail::team::setEvent(handle_.id, detail::team::pack(value, loc), loc);
    }
    [[nodiscard]] auto wait(const std::source_location &loc = std::source_location::current()) const -> T {
        detail::team::requireTeamProcess(loc);
        return detail::team::take<T>(detail::team::waitEvent(handle_.id, loc), loc);
    }

  private:
    friend struct detail::team::HandleAccess;
    explicit Event(detail::team::Handle handle) : handle_(handle) {}
    detail::team::Handle handle_;
};

template <> class Event<void> {
  public:
    void set(const std::source_location &loc = std::source_location::current()) const {
        detail::team::requireTeamProcess(loc);
        detail::team::setEvent(handle_.id, {}, loc);
    }
    void wait(const std::source_location &loc = std::source_location::current()) const {
        detail::team::requireTeamProcess(loc);
        (void)detail::team::waitEvent(handle_.id, loc);
    }

  private:
    friend struct detail::team::HandleAccess;
    explicit Event(detail::team::Handle handle) : handle_(handle) {}
    detail::team::Handle handle_;
};

// Each value goes to one receiver, in the order it was sent.
template <class T> class Channel {
  public:
    // Waits while the channel is full.
    void send(const T &value, const std::source_location &loc = std::source_location::current()) const {
        detail::team::requireTeamProcess(loc);
        detail::team::sendValue(handle_.id, detail::team::pack(value, loc), loc);
    }
    // Waits for a value. Empty once the channel is closed and every value was received.
    [[nodiscard]] auto receive(const std::source_location &loc = std::source_location::current()) const -> std::optional<T> {
        detail::team::requireTeamProcess(loc);
        const auto bytes = detail::team::receiveValue(handle_.id, loc);
        if (!bytes)
            return std::nullopt;
        return std::optional<T>(detail::team::take<T>(*bytes, loc));
    }
    void close(const std::source_location &loc = std::source_location::current()) const {
        detail::team::requireTeamProcess(loc);
        detail::team::closeChannel(handle_.id, loc);
    }

  private:
    friend struct detail::team::HandleAccess;
    explicit Channel(detail::team::Handle handle) : handle_(handle) {}
    detail::team::Handle handle_;
};

// Releases everyone when each process that was given it has arrived. Then it can be used again.
class Barrier {
  public:
    void arrive_and_wait(const std::source_location &loc = std::source_location::current()) const {
        detail::team::requireTeamProcess(loc);
        detail::team::arriveAndWait(handle_.id, loc);
    }

  private:
    friend struct detail::team::HandleAccess;
    explicit Barrier(detail::team::Handle handle) : handle_(handle) {}
    detail::team::Handle handle_;
};

// End this process as a crash would: at once, without destructors, exit handlers or flushed streams.
[[noreturn]] GENTEST_RUNTIME_API void crash();

struct TeamOptions {
    // For the whole run, from starting the first process until the last one is gone.
    std::chrono::milliseconds timeout{30000};
};

// A process that a team will start.
class TeamProcess {
  public:
    // The name in reports. The default is the function's name.
    GENTEST_RUNTIME_API auto named(std::string name) -> TeamProcess &;
    // The process must end with gentest::crash(). Anything else fails the test.
    GENTEST_RUNTIME_API auto expect_crash() -> TeamProcess &;

  private:
    friend class Team;
    TeamProcess(detail::team::State &team, std::size_t index) : team_(&team), index_(index) {}
    detail::team::State *team_;
    std::size_t          index_;
};

// Functions that run together, each in its own process.
class Team {
  public:
    GENTEST_RUNTIME_API explicit Team(TeamOptions options = {}, const std::source_location &loc = std::source_location::current());
    // A team that was never run fails the test.
    GENTEST_RUNTIME_API ~Team();
    Team(const Team &)            = delete;
    Team &operator=(const Team &) = delete;

    template <class T = void> [[nodiscard]] auto event(std::string name) -> Event<T> {
        return detail::team::HandleAccess::make<Event<T>>(addEvent(std::move(name)));
    }
    template <class T> [[nodiscard]] auto channel(std::string name, std::size_t capacity = 1024) -> Channel<T> {
        return detail::team::HandleAccess::make<Channel<T>>(addChannel(std::move(name), capacity));
    }
    [[nodiscard]] auto barrier(std::string name) -> Barrier {
        return detail::team::HandleAccess::make<Barrier>(addBarrier(std::move(name)));
    }

    // Add one process that calls Function(args...). Nothing starts before run().
    template <auto Function, class... Args> auto add(Args &&...args) -> TeamProcess {
        static_assert(detail::team::is_team_function<decltype(Function)>, "gentest: a team runs plain functions that return void");
        detail::team::ArgumentWriter writer;
        if constexpr (detail::team::is_team_function<decltype(Function)>) {
            using Call = detail::team::Call<Function, decltype(Function)>;
            static_assert(sizeof...(Args) == Call::arity, "gentest: add() takes one argument for each parameter of the function");
            if constexpr (sizeof...(Args) == Call::arity) {
                Call::write(writer, std::forward<Args>(args)...);
                return addProcess(Call::index, std::move(writer));
            }
        }
        return addProcess(0, std::move(writer));
    }

    // Start every process, wait until all are gone, and record what went wrong. A team runs once.
    // Returns whether everything was right.
    GENTEST_RUNTIME_API auto run(const std::source_location &loc = std::source_location::current()) -> bool;
    // The same, while other async tests keep running.
    GENTEST_RUNTIME_API auto run_async(std::source_location loc = std::source_location::current()) -> awaitable<bool>;

  private:
    [[nodiscard]] GENTEST_RUNTIME_API auto addEvent(std::string name) -> detail::team::Handle;
    [[nodiscard]] GENTEST_RUNTIME_API auto addChannel(std::string name, std::size_t capacity) -> detail::team::Handle;
    [[nodiscard]] GENTEST_RUNTIME_API auto addBarrier(std::string name) -> detail::team::Handle;
    GENTEST_RUNTIME_API auto               addProcess(std::size_t function, detail::team::ArgumentWriter arguments) -> TeamProcess;

    std::unique_ptr<detail::team::State> state_;
};

} // namespace gentest
