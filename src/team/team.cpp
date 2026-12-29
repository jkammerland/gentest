#include "gentest/team.h"

#include "gentest/context.h"
#include "gentest/detail/runtime_context.h"
#include "team.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <exception>
#include <fmt/format.h>
#include <mutex>
#include <set>
#include <stop_token>
#include <system_error>
#include <thread>
#include <utility>

namespace gentest::detail::team {
namespace {

struct Table {
    std::mutex           mutex;
    std::deque<Function> functions; // A library can add some later, while a test uses others.
};

auto table() -> Table & {
    static Table instance;
    return instance;
}

// "auto ...functionText() [Function = &ns::name<int>]" and the like, as far as "name".
auto shortName(std::string_view text) -> std::string {
    if (const auto at = text.find("functionText<"); at != text.npos && text.ends_with(">(void)")) {
        // MSVC: functionText<void __cdecl ns::name(int)>(void).
        text = text.substr(at + 13, text.size() - at - 13 - 7);
        if (const auto convention = text.find("__cdecl "); convention != text.npos)
            text.remove_prefix(convention + 8);
    } else if (const auto start = text.find("Function = "); start != text.npos) {
        // GCC lists more names after a semicolon.
        text = text.substr(start + 11);
        text = text.substr(0, text.find(';'));
        if (text.ends_with(']'))
            text.remove_suffix(1);
    }

    // Take what follows the last "::" outside brackets, without template arguments or parameters.
    std::size_t start = 0;
    std::size_t end   = text.size();
    int         depth = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '<' || c == '(' || c == '{') {
            if (depth++ == 0 && i > start)
                end = i;
        } else if (c == '>' || c == ')' || c == '}') {
            --depth;
        } else if (depth == 0 && c == ':') {
            start = i + 1;
            end   = text.size();
        }
    }
    text = text.substr(start, end - start);
    while (!text.empty() && (text.front() == '&' || text.front() == ' '))
        text.remove_prefix(1);
    // A module adds its own name.
    return std::string(text.substr(0, text.find('@')));
}

struct Issue {
    std::string text;
    std::string file;
    unsigned    line = 0;
    FailureKind kind = FailureKind::other;
};

struct Outcome {
    std::vector<Issue>         issues;
    std::vector<std::string>   logs;
    std::optional<std::string> skip;
};

} // namespace

void refuseXfail() {
    if (const auto context = current_test())
        context->xfail_refused.store(true, std::memory_order_relaxed);
}

auto registerFunction(Entry entry, std::string_view text) -> std::size_t {
    auto           &all = table();
    std::lock_guard lock(all.mutex);
    all.functions.push_back({.entry = entry, .text = std::string(text)});
    return all.functions.size() - 1;
}

auto findFunction(std::uint64_t index) -> const Function * {
    auto           &all = table();
    std::lock_guard lock(all.mutex);
    return index < all.functions.size() ? &all.functions[index] : nullptr;
}

void runPrivateMode() {
    auto found = readPrivateMode();
    if (!found)
        return;

    // Only the program that started this one can know the token. An inherited environment
    // variable alone must not make this process a supervisor.
    FrameBuffer            in;
    std::optional<Message> greeting;
    const auto             limit = Clock::now() + std::chrono::seconds(10);
    while (!(greeting = in.next<Message>()) && !in.broken())
        if (found->stream.read(in, limit) != Stream::Read::data)
            break;
    if (!greeting || greeting->op != Op::greeting || greeting->text != found->token) {
        (void)std::fputs("gentest: this program was asked to run a part of a gentest::Team, but not by its test\n", stderr);
        std::_Exit(1);
    }

    if (found->mode == "supervisor")
        runSupervisor(std::move(found->stream));
    runMember(std::move(found->stream));
}

struct State {
    TeamOptions          options;
    std::source_location loc;
    std::uint32_t        id         = 0;
    int                  exceptions = 0; // How many were in flight when the team was made.
    bool                 started    = false;

    std::vector<ObjectPlan>  objects;
    std::vector<ProcessPlan> processes;
    std::vector<Bytes>       arguments;
    std::vector<std::size_t> default_names; // Processes that kept their function's name.
    std::vector<std::string> mistakes;

    // run() reports them all, so that the test is stopped before anything starts.
    void mistake(std::string text) {
        if (started)
            fail(text, loc);
        else
            mistakes.push_back(std::move(text));
    }

    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a kind of thing, then its name, as in the message.
    void checkName(std::string_view what, std::string_view name) {
        const bool valid = !name.empty() && name.size() <= max_name &&
                           std::ranges::none_of(name, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7f; });
        if (!valid)
            mistake(fmt::format("the name of {} must be one line of 1 to {} bytes", what, max_name));
    }

    auto addObject(ObjectKind kind, std::string name, std::size_t capacity) -> Handle {
        checkName(kind == ObjectKind::event ? "an event" : kind == ObjectKind::channel ? "a channel" : "a barrier", name);
        if (started)
            mistake(fmt::format("'{}' was added after run()", name));
        objects.push_back({.kind = kind, .name = std::move(name), .capacity = capacity});
        return {.id = static_cast<std::uint32_t>(objects.size() - 1), .team = id};
    }

    // Two processes that run one function get different names, unless the test chose them.
    void nameRepeatedFunctions() {
        std::set<std::string> taken;
        for (std::size_t i = 0; i < processes.size(); ++i)
            if (std::ranges::find(default_names, i) == default_names.end())
                taken.insert(processes[i].name);
        for (const auto i : default_names) {
            const auto base = processes[i].name;
            for (int n = 2; !taken.insert(processes[i].name).second; ++n)
                processes[i].name = fmt::format("{}#{}", base, n);
        }
    }

    void findMistakes() {
        if (processes.empty())
            mistake("nothing was added to the team");
        if (options.timeout <= std::chrono::milliseconds::zero())
            mistake("the timeout must be positive");

        std::set<std::string> seen;
        for (const auto &process : processes) {
            checkName("a process", process.name);
            if (!seen.insert(process.name).second)
                mistake(fmt::format("two processes are named '{}'", process.name));
        }
        seen.clear();
        for (const auto &object : objects)
            if (!seen.insert(object.name).second)
                mistake(fmt::format("two events, channels or barriers are named '{}'", object.name));
    }

    // Report mistakes in how the test uses the team. Nothing starts if there is one.
    auto start(const std::source_location &where) -> bool {
        require_owner_context("a team was run");
        if (started) {
            fail("a team runs once. Make a new one", where);
            return false;
        }
        nameRepeatedFunctions();
        findMistakes();
        started = true;
        if (inTeamProcess()) {
            fail("a function of a team can't run another team", where);
            return false;
        }
        if (!mistakes.empty()) {
            std::vector<Issue> issues;
            issues.reserve(mistakes.size());
            for (const auto &text : mistakes)
                issues.push_back({.text = failure_text("team", where, text), .file = where.file_name(), .line = where.line()});
            report(std::move(issues));
            return false;
        }

        // What the test printed comes before what its processes print.
        flushOutput();
        return true;
    }

    static void report(std::vector<Issue> issues) {
        // One failure that xfail() must not cover is enough.
        if (std::ranges::any_of(issues, [](const Issue &issue) { return issue.kind != FailureKind::found; }))
            refuseXfail();

        // A measured call ends at its first failure, so it gets all of them in one.
        if (bench_phase() == BenchPhase::Call) {
            for (std::size_t i = 1; i < issues.size(); ++i)
                issues.front().text += "\n" + issues[i].text;
            issues.resize(std::min<std::size_t>(issues.size(), 1));
        }
        for (auto &issue : issues)
            record_failure_at(std::move(issue.text), std::move(issue.file), issue.line);
    }

    static void fail(std::string_view text, const std::source_location &where) {
        refuseXfail();
        record_failure(failure_text("team", where, text), where);
    }

    // Start the supervisor, and return what it reports. Needs no test context, so any thread can do it.
    [[nodiscard]] auto execute(const std::atomic<bool> &cancelled) const -> Outcome {
        Outcome out;
        try {
            const auto limit    = std::min(options.timeout, std::chrono::milliseconds(std::chrono::hours(24 * 30)));
            const auto deadline = Clock::now() + limit;
            follow(out, deadline, cancelled);
        } catch (const std::system_error &error) {
            out.issues.push_back({.text = fmt::format("team: its supervisor could not be started: {}", error.what())});
        }
        return out;
    }

    static void record(Outcome &outcome) {
        for (const auto &text : outcome.logs)
            log(text);
        report(outcome.issues);
        if (outcome.issues.empty() && outcome.skip)
            skip(*outcome.skip);
    }

  private:
    [[nodiscard]] auto plan(Clock::time_point deadline) const -> std::vector<Bytes> {
        std::vector<Bytes> frames;
        frames.push_back(frame(Plan{.deadline   = std::chrono::duration_cast<Clock::duration>(deadline.time_since_epoch()).count(),
                                    .timeout_ms = options.timeout.count(),
                                    .objects    = objects,
                                    .processes  = processes}));
        for (const auto &value : arguments)
            frames.push_back(frame(Message{.op = Op::begin, .value = value}));
        return frames;
    }

    void follow(Outcome &out, Clock::time_point deadline, const std::atomic<bool> &cancelled) const {
        SupervisorProcess supervisor("supervisor");
        const auto        limit = deadline + supervisor_margin;
        const auto        fail  = [&](std::string text) { out.issues.push_back({.text = std::move(text)}); };

        FrameBuffer   in;
        bool          identified = false; // It got as far as gentest::run_all_tests().
        bool          done       = false;
        bool          lost       = false;
        std::uint32_t arrived    = 0;
        while (!done) {
            while (const auto message = in.next<Message>()) {
                if (message->op == Op::issue) {
                    ++arrived;
                    out.issues.push_back({.text = message->text,
                                          .file = message->file,
                                          .line = message->line,
                                          .kind = static_cast<FailureKind>(message->object)});
                } else if (message->op == Op::log) {
                    out.logs.push_back(message->text);
                } else if (message->op == Op::skip) {
                    out.skip = message->text;
                } else if (message->op == Op::done) {
                    done = true;
                    if (message->object != arrived)
                        fail(fmt::format("team: {} failures were reported, but {} arrived", message->object, arrived));
                } else if (message->op == Op::hello && !identified) {
                    identified = message->text == programIdentity();
                    if (!identified) {
                        fail("team: the program on disk is no longer the one that is running. Was it rebuilt while the tests ran?");
                        return;
                    }
                    // A supervisor that doesn't read must not hold the test for longer than it may take.
                    for (const auto &bytes : plan(deadline))
                        if (!supervisor.stream().write(bytes, limit))
                            break;
                }
            }
            if (done)
                break;

            if (cancelled.load(std::memory_order_acquire))
                break;
            // Look around now and then: cancellation has no channel, and another program can hold this one open.
            // What the supervisor sent before its end is here once that is known, so ask before reading.
            const bool ended = supervisor.ended();
            const auto slice = std::min(limit, Clock::now() + std::chrono::milliseconds(20));
            const auto got   = supervisor.stream().read(in, slice);
            lost             = got == Stream::Read::closed || in.broken() || (got == Stream::Read::timeout && ended);
            if (lost)
                break;
            // The test run may have been stopped for longer than this, and the result be there.
            if (got == Stream::Read::timeout && Clock::now() >= limit) {
                const auto time = (options.timeout + supervisor_margin).count();
                if (identified)
                    fail(fmt::format("team: its supervisor did not answer within {} ms", time));
                else
                    fail(fmt::format("team: the restarted program did not get to gentest::run_all_tests() within {} ms. {}", time, hint));
                break;
            }
        }

        // Its channel closes a moment before the system knows how it ended.
        const auto patience = Clock::now() + std::chrono::seconds(1);
        while (lost && !in.broken() && !supervisor.ended() && Clock::now() < patience)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));

        const bool stopped = supervisor.stop(done);
        if (lost && (identified || in.broken()))
            fail("team: its supervisor ended without a result");
        else if (lost)
            fail(fmt::format("team: the restarted program {} before gentest::run_all_tests() could answer. {}",
                             supervisor.end() ? supervisor.end()->describe() : "was lost", hint));
        if (!stopped)
            fail("team: some of its processes may still be running");
    }

    static constexpr const char *hint = "main() runs in every process of a team";
};

} // namespace gentest::detail::team

namespace gentest {
namespace {

using detail::team::State;

// Runs a team on a thread of its own, so that other async tests continue.
class TeamRun {
  public:
    explicit TeamRun(const State &state) : state_(state) {}
    TeamRun(const TeamRun &)            = delete;
    TeamRun &operator=(const TeamRun &) = delete;
    ~TeamRun() {
        // Also when the test is abandoned while it waits.
        continuation_.cancel();
        cancel_.reset();
        cancelled_.store(true, std::memory_order_release);
        if (thread_.joinable())
            thread_.join();
    }

    [[nodiscard]] static auto     await_ready() noexcept -> bool { return false; }
    template <class Promise> void await_suspend(std::coroutine_handle<Promise> handle) {
        continuation_ = handle.promise().make_continuation();
        cancel_.emplace(continuation_.stop_token(), Cancel{&cancelled_});
        thread_ = std::thread([this] {
            outcome_ = state_.execute(cancelled_);
            (void)continuation_.try_invoke();
        });
    }
    void await_resume() {
        thread_.join();
        cancel_.reset();
        // What the team found before a deadline ended this wait still counts.
        State::record(outcome_);
        if (cancelled_.load(std::memory_order_acquire))
            throw async::operation_cancelled{};
    }

    [[nodiscard]] auto passed() const -> bool { return outcome_.issues.empty(); }

  private:
    struct Cancel {
        std::atomic<bool> *cancelled;
        void               operator()() const noexcept { cancelled->store(true, std::memory_order_release); }
    };

    const State                              &state_;
    detail::team::Outcome                     outcome_;
    std::atomic<bool>                         cancelled_{false};
    async::continuation_handle                continuation_;
    std::optional<std::stop_callback<Cancel>> cancel_;
    std::thread                               thread_;
};

} // namespace

auto TeamProcess::named(std::string name) -> TeamProcess & {
    std::erase(team_->default_names, index_);
    team_->processes[index_].name = std::move(name);
    return *this;
}

auto TeamProcess::expect_crash() -> TeamProcess & {
    team_->processes[index_].expect_crash = true;
    return *this;
}

Team::Team(TeamOptions options, const std::source_location &loc) : state_(std::make_unique<State>()) {
    static std::atomic<std::uint32_t> teams{0};
    state_->options    = options;
    state_->loc        = loc;
    state_->id         = ++teams;
    state_->exceptions = std::uncaught_exceptions();
}

Team::~Team() {
    if (state_->started || std::uncaught_exceptions() > state_->exceptions)
        return;
    const auto context = detail::current_test();
    if (!context || detail::current_context_role() != detail::CurrentContextRole::Owner ||
        context->has_failures.load(std::memory_order_relaxed))
        return;

    // A failure must not throw out of a destructor.
    detail::DeferredFailureScope deferred;
    State::fail("this team was never run, so it tested nothing", state_->loc);
}

auto Team::addEvent(std::string name) -> detail::team::Handle {
    return state_->addObject(detail::team::ObjectKind::event, std::move(name), 0);
}

auto Team::addChannel(std::string name, std::size_t capacity) -> detail::team::Handle {
    if (capacity == 0)
        state_->mistake(fmt::format("channel '{}' has no room for a value", name));
    return state_->addObject(detail::team::ObjectKind::channel, std::move(name), capacity);
}

auto Team::addBarrier(std::string name) -> detail::team::Handle {
    return state_->addObject(detail::team::ObjectKind::barrier, std::move(name), 0);
}

auto Team::addProcess(std::size_t function, detail::team::ArgumentWriter arguments) -> TeamProcess {
    const auto *found = detail::team::findFunction(function);
    const auto  name  = found ? detail::team::shortName(found->text) : std::string("function");
    if (state_->started)
        state_->mistake(fmt::format("'{}' was added after run()", name));
    if (arguments.out.size() > detail::team::max_value)
        state_->mistake(fmt::format("the arguments of '{}' take {} bytes. The limit is 16 MiB", name, arguments.out.size()));
    if (!arguments.ok())
        state_->mistake(
            fmt::format("the arguments of '{}' nest more than {} levels of structs and containers", name, detail::team::max_depth));
    for (const auto number : arguments.misfits)
        state_->mistake(fmt::format("argument {} of '{}' is out of range for its parameter", number, name));

    detail::team::ProcessPlan process{.name = name, .function = function, .function_text = found ? found->text : std::string{}};
    for (const auto handle : arguments.handles) {
        if (handle.team != state_->id)
            state_->mistake(fmt::format("'{}' was given an event, channel or barrier of another team", name));
        else if (std::ranges::find(process.holds, handle.id) == process.holds.end())
            process.holds.push_back(handle.id);
    }

    state_->default_names.push_back(state_->processes.size());
    state_->processes.push_back(std::move(process));
    state_->arguments.push_back(std::move(arguments.out));
    return {*state_, state_->processes.size() - 1};
}

auto Team::run(const std::source_location &loc) -> bool {
    if (!state_->start(loc))
        return false;
    const std::atomic<bool> cancelled{false};
    auto                    outcome = state_->execute(cancelled);
    State::record(outcome);
    return outcome.issues.empty();
}

auto Team::run_async(std::source_location loc) -> awaitable<bool> {
    if (!state_->start(loc))
        co_return false;
    TeamRun run(*state_);
    co_await run;
    co_return run.passed();
}

} // namespace gentest
