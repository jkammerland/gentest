#include "team.h"

#include <algorithm>
#include <cstdlib>
#include <deque>
#include <fmt/format.h>
#include <map>
#include <optional>
#include <set>
#include <system_error>
#include <utility>
#include <vector>

namespace gentest::detail::team {
namespace {

// Owns the processes, events, channels and barriers of one team. It runs no code of the test,
// so a test that hangs or crashes can't stop it from reporting that.
class Supervisor {
  public:
    explicit Supervisor(Stream test) : test_(hub_.adopt(std::move(test))) {}

    [[noreturn]] void main() {
        hub_.send(test_, frame(Message{.op = Op::hello, .text = programIdentity()}));
        receivePlan();
        if (startProcesses())
            while (step()) {}
        stopProcesses();
        report();
        hub_.end();
    }

  private:
    enum class State : std::uint8_t { starting, ready, running, returned, ended };

    // What a process asked for and has not been given yet.
    struct Request {
        Message       message;
        std::uint64_t order = 0; // The one that has waited longest is served first.
    };

    struct Process {
        ProcessPlan            plan;
        Bytes                  arguments;
        std::size_t            peer = 0;
        FrameBuffer            in;
        State                  state = State::starting;
        std::optional<Request> request;
        std::string            last; // What it was given last.
        std::string            how;  // How it ended.
        std::string            skip_reason;
        std::uint32_t          failures     = 0;
        bool                   crashing     = false; // It called crash().
        bool                   skipped      = false;
        bool                   failed       = false; // Its function didn't get to its end.
        bool                   disconnected = false;
        bool                   corrupt      = false; // It sent something unreadable.
    };

    struct Object {
        ObjectPlan               plan;
        std::optional<Bytes>     value;
        std::deque<Bytes>        queue;
        bool                     closed = false;
        std::vector<std::size_t> holders;
        std::set<std::size_t>    senders;
        std::set<std::size_t>    receivers;
    };

    // Reports.

    void issue(std::string text, FailureKind kind = FailureKind::other, std::string file = {}, std::uint32_t line = 0) {
        ++issues_;
        hub_.send(test_, frame(Message{.op     = Op::issue,
                                       .object = static_cast<std::uint32_t>(kind),
                                       .line   = line,
                                       .text   = std::move(text),
                                       .file   = std::move(file)}));
    }
    // Something ended a process before its time. The others may depend on it, so stop them.
    void fatal(std::string text) {
        issue(std::move(text));
        stop_ = true;
    }

    [[nodiscard]] auto named(const Message &request) const -> std::string {
        const auto &plan = objects_[request.object].plan;
        switch (plan.kind) {
        case ObjectKind::event: return fmt::format("event '{}'", plan.name);
        case ObjectKind::channel: return fmt::format("channel '{}'", plan.name);
        case ObjectKind::barrier: break;
        }
        return fmt::format("barrier '{}'", plan.name);
    }

    [[nodiscard]] auto wanted(const Message &request) const -> std::string {
        switch (request.op) {
        case Op::receive: return fmt::format("a value from {}", named(request));
        case Op::send: return fmt::format("room in {}", named(request));
        default: return named(request);
        }
    }

    // What a process waits for, and where. Empty if it doesn't.
    [[nodiscard]] auto awaited(const Process &process) const -> std::string {
        if (!process.request)
            return {};
        const auto &message = process.request->message;
        return fmt::format("{} at {}", wanted(message), message.where);
    }

    [[nodiscard]] auto doing(const Process &process, bool late) const -> std::string {
        if (process.state == State::ended)
            return process.how;
        if (process.state == State::returned)
            return fmt::format("{}{}", process.skipped ? "skipped" : "returned", late ? ", but its process has not ended" : "");
        if (process.state != State::running)
            return "starting";
        if (process.crashing)
            return "called gentest::crash()";
        if (process.disconnected)
            return "running, but it closed gentest's channel";
        if (process.request)
            return fmt::format("waiting for {}", awaited(process));
        return process.last.empty() ? "running" : fmt::format("running, last got {}", process.last);
    }

    [[nodiscard]] auto everyone(bool late) const -> std::string {
        std::string text;
        for (const auto &process : processes_)
            text += fmt::format("\n  {}: {}", process.plan.name, doing(process, late));
        return text;
    }

    // Messages.

    // Wait for the next events and handle them. Returns whether there were any.
    auto pump(Clock::time_point deadline) -> bool {
        const auto events = hub_.wait(deadline);
        for (const auto &event : events) {
            if (event.peer == test_)
                fromTest(event);
            else
                fromProcess(processes_[event.peer - first_], event);
        }
        return !events.empty();
    }

    void fromTest(const Hub::Event &event) {
        if (event.kind == Hub::Event::Kind::bytes)
            in_.append(event.bytes);
        else
            abandon();
    }

    void fromProcess(Process &process, const Hub::Event &event) {
        switch (event.kind) {
        case Hub::Event::Kind::closed: process.disconnected = true; return;
        case Hub::Event::Kind::ended: ended(process, event.end); return;
        case Hub::Event::Kind::bytes: break;
        }
        process.in.append(event.bytes);
        while (!process.corrupt) {
            const auto message = process.in.next<Message>();
            if (!message)
                break;
            receive(process, *message);
        }
        if (process.in.broken())
            corrupt(process);
    }

    void corrupt(Process &process) {
        if (!std::exchange(process.corrupt, true))
            fatal(fmt::format("[{}] sent something that gentest can't read. Does the function write to file descriptors that it "
                              "didn't open?",
                              process.plan.name));
    }

    void receive(Process &process, const Message &message) {
        switch (message.op) {
        case Op::hello:
            if (message.text != programIdentity())
                fatal(fmt::format("[{}] started a different program. Was it rebuilt while the tests ran?", process.plan.name));
            process.state = State::ready;
            return;

        case Op::failure:
            // A process can still see that others were stopped, and fail because of it.
            if (stopping_)
                return;
            if (process.failures < max_failures)
                issue(fmt::format("[{}] {}", process.plan.name, message.text), static_cast<FailureKind>(message.object), message.file,
                      message.line);
            if (++process.failures == max_failures)
                fatal(fmt::format("[{}] failed {} times, so the team was stopped", process.plan.name, max_failures));
            return;

        case Op::log:
            hub_.send(test_, frame(Message{.op = Op::log, .text = fmt::format("[{}] {}", process.plan.name, message.text)}));
            return;

        case Op::crash:
            count(process, message.object);
            process.crashing = true;
            return;

        case Op::returned:
            count(process, message.object);
            process.state       = State::returned;
            process.skipped     = static_cast<Return>(message.line) == Return::skipped;
            process.failed      = static_cast<Return>(message.line) == Return::failed;
            process.skip_reason = message.text;
            // Its failure is reported already. The others may wait for what it didn't do.
            stop_ = stop_ || process.failed;
            if (process.failed && process.failures == 0 && !stopping_)
                issue(fmt::format("[{}] ended its function early, but didn't say why", process.plan.name));
            return;

        case Op::set:
        case Op::wait:
        case Op::send:
        case Op::receive:
        case Op::close:
        case Op::arrive:
            if (message.object >= objects_.size() || process.request)
                break;
            if (process.state == State::returned) {
                if (!stopping_)
                    fatal(fmt::format("[{}] used {} at {} after its function had returned", process.plan.name, named(message),
                                      message.where));
                return;
            }
            if (process.state != State::running)
                break;
            process.request = Request{.message = message, .order = ++requests_};
            return;

        default: break;
        }
        corrupt(process);
    }

    void count(const Process &process, std::uint32_t sent) {
        if (process.failures != sent && !stopping_)
            issue(fmt::format("[{}] reported {} failures, but {} arrived", process.plan.name, sent, process.failures));
    }

    void ended(Process &process, const ProcessEnd &end) {
        const auto before = std::exchange(process.state, State::ended);
        process.how       = before != State::returned || !end.success() ? end.describe() : process.skipped ? "skipped" : "returned";
        process.request.reset();
        // What happens after an unreadable message is a consequence of that.
        if (process.corrupt)
            return;

        const auto &name = process.plan.name;
        if (process.crashing && end.plannedCrash()) {
            process.how = "called gentest::crash()";
            if (before != State::running)
                fatal(fmt::format("[{}] called gentest::crash() after its function had returned", name));
            else if (!process.plan.expect_crash)
                fatal(fmt::format("[{}] called gentest::crash(), but the test doesn't expect that. Use expect_crash()", name));
            return;
        }

        // One that ended in another way was already on its way out, and may be the cause of it all.
        if (stopping_ && end.stopped()) {
            if (end.cut_short)
                fatal(fmt::format("[{}] crashed{}, and was stopped while the system saved its core dump", name,
                                  before == State::returned ? " after its function had returned" : ""));
            return;
        }

        if (before == State::starting || before == State::ready) {
            fatal(fmt::format("[{}] {} before its function started. Does main() call gentest::run_all_tests()?", name, process.how));
        } else if (before == State::running) {
            const auto after = process.last.empty() ? std::string{} : fmt::format(", after it got {}", process.last);
            fatal(fmt::format("[{}] {} before its function returned{}", name, process.how, after));
        } else if (!end.success()) {
            fatal(fmt::format("[{}] {} after its function had returned", name, process.how));
        } else if (process.plan.expect_crash && !process.failed && !process.skipped) {
            fatal(fmt::format("[{}] was expected to crash, but its function returned", name));
        }
    }

    // Starting.

    void receivePlan() {
        // Until the plan is here, the test alone keeps the time.
        std::optional<Plan> plan;
        while (!(plan = in_.next<Plan>()))
            in_.broken() ? abandon() : (void)pump(Clock::time_point::max());

        deadline_ = Clock::time_point(Clock::duration(plan->deadline));
        timeout_  = plan->timeout_ms;
        for (auto &object : plan->objects)
            objects_.push_back({.plan = std::move(object)});
        for (auto &process : plan->processes) {
            for (const auto id : process.holds)
                objects_.at(id).holders.push_back(processes_.size());

            std::optional<Message> arguments;
            while (!(arguments = in_.next<Message>()))
                in_.broken() ? abandon() : (void)pump(deadline_);
            processes_.push_back({.plan = std::move(process), .arguments = std::move(arguments->value)});
        }
    }

    // No function runs until every process has started and proved that it is the same program.
    auto startProcesses() -> bool {
        first_ = test_ + 1;
        for (auto &process : processes_) {
            try {
                process.peer = hub_.launch("member");
            } catch (const std::system_error &error) {
                process.how   = "not started";
                process.state = State::ended;
                fatal(fmt::format("[{}] could not be started: {}", process.plan.name, error.what()));
                return false;
            }
        }

        while (!stop_ && !std::ranges::all_of(processes_, [](const Process &process) { return process.state == State::ready; })) {
            if (outOfTime())
                return false;
            pump(deadline_);
        }
        if (stop_)
            return false;

        for (auto &process : processes_) {
            process.state = State::running;
            hub_.send(process.peer, frame(Message{.op     = Op::begin,
                                                  .object = static_cast<std::uint32_t>(process.plan.function),
                                                  .text   = process.plan.function_text,
                                                  .name   = process.plan.name,
                                                  .value  = std::move(process.arguments)}));
        }
        return true;
    }

    // Running.

    auto step() -> bool {
        serve();
        if (stop_)
            return false;

        if (std::ranges::all_of(processes_, [](const Process &process) { return process.state == State::ended; })) {
            findUnread();
            return false;
        }

        if (const auto who = stuck(false); !who.empty() && !std::ranges::any_of(processes_, [&](const auto &p) { return dying(p); })) {
            // What a process skipped is no failure of those that waited for it.
            const bool skipped = std::ranges::any_of(processes_, &Process::skipped);
            const auto blamed  = skipped ? stuck(true) : who;
            if (!blamed.empty()) {
                const auto &process = processes_[blamed.front()];
                fatal(fmt::format("[{}] waits for {}, but nobody can end that wait:{}", process.plan.name, awaited(process),
                                  everyone(false)));
                return false;
            }

            // The others can still fail, so the test is only skipped once nobody else is left.
            const auto left = std::ranges::count_if(processes_, [](const Process &process) { return process.state != State::ended; });
            if (std::cmp_equal(left, who.size())) {
                findUnread();
                return false;
            }
        }

        if (outOfTime())
            return false;
        pump(deadline_);
        return true;
    }

    auto outOfTime() -> bool {
        if (Clock::now() < deadline_)
            return false;
        fatal(fmt::format("team: not finished after {} ms:{}", timeout_, everyone(true)));
        return true;
    }

    void answer(Process &process, Op op, Bytes value = {}, std::string text = {}) {
        process.request.reset();
        hub_.send(process.peer, frame(Message{.op = op, .text = std::move(text), .value = std::move(value)}));
    }

    // Give every process what it waits for, if it is there. One answer can make another possible.
    void serve() {
        for (bool more = true; std::exchange(more, false);) {
            std::map<std::uint64_t, std::size_t> waiting;
            for (std::size_t i = 0; i < processes_.size(); ++i)
                if (const auto &request = processes_[i].request)
                    waiting.emplace(request->order, i);
            for (const auto &[order, i] : waiting)
                more |= serve(i);
        }
    }

    auto serve(std::size_t index) -> bool {
        auto &process = processes_[index];
        if (!process.request)
            return false;
        auto &message = process.request->message;
        auto &object  = objects_[message.object];
        auto  got     = message.op == Op::set || message.op == Op::close ? std::string{} : wanted(message);

        switch (message.op) {
        case Op::set:
            if (object.value) {
                answer(process, Op::refused, {}, fmt::format("event '{}' is already set", object.plan.name));
                return true;
            }
            object.value = std::move(message.value);
            answer(process, Op::reply);
            return true;

        case Op::wait:
            if (!object.value)
                return false;
            answer(process, Op::reply, *object.value);
            break;

        case Op::send:
            if (object.closed) {
                answer(process, Op::refused, {}, fmt::format("channel '{}' is closed", object.plan.name));
                return true;
            }
            if (object.queue.size() >= object.plan.capacity)
                return false;
            object.senders.insert(index);
            object.queue.push_back(std::move(message.value));
            answer(process, Op::reply);
            return true;

        case Op::receive:
            if (!object.queue.empty()) {
                object.receivers.insert(index);
                answer(process, Op::reply, std::move(object.queue.front()));
                object.queue.pop_front();
            } else if (object.closed) {
                answer(process, Op::empty);
                got = fmt::format("the end of channel '{}'", object.plan.name);
            } else {
                return false;
            }
            break;

        case Op::close:
            object.closed = true;
            answer(process, Op::reply);
            return true;

        default: { // The last one to arrive at a barrier releases everyone.
            const auto id = message.object;
            if (!std::ranges::all_of(object.holders, [&](std::size_t holder) { return arrived(holder, id); }))
                return false;
            for (const auto holder : object.holders) {
                answer(processes_[holder], Op::reply);
                processes_[holder].last = got;
            }
            return true;
        }
        }
        process.last = std::move(got);
        return true;
    }

    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a process, then a barrier, both by their place in the plan.
    [[nodiscard]] auto arrived(std::size_t index, std::uint32_t barrier) const -> bool {
        const auto &request = processes_[index].request;
        return request && request->message.op == Op::arrive && request->message.object == barrier;
    }

    // Whether a process that waits is about to end, because another of its threads crashed. That explains the other waits.
    [[nodiscard]] auto dying(const Process &process) const -> bool {
        return process.request && (process.crashing || process.disconnected || hub_.isEnding(process.peer));
    }

    // The processes whose wait nobody can end. A process that still runs its function may do anything with what it
    // was given. So may one that waits, once somebody can end that wait.
    [[nodiscard]] auto stuck(bool skipped_ones_could_help) const -> std::vector<std::size_t> {
        std::vector<bool> can(processes_.size());
        for (std::size_t i = 0; i < processes_.size(); ++i) {
            const auto &process = processes_[i];
            can[i] =
                (process.state == State::running && !process.request && !process.crashing) || (process.skipped && skipped_ones_could_help);
        }

        for (bool more = true; std::exchange(more, false);) {
            for (std::size_t i = 0; i < processes_.size(); ++i) {
                const auto &request = processes_[i].request;
                if (can[i] || !request)
                    continue;
                const auto &message = request->message;
                const auto &holders = objects_[message.object].holders;
                const bool  ends =
                    message.op == Op::arrive
                        ? std::ranges::all_of(holders, [&](std::size_t holder) { return can[holder] || arrived(holder, message.object); })
                        : std::ranges::any_of(holders, [&](std::size_t holder) { return holder != i && can[holder]; });
                if (ends)
                    can[i] = more = true;
            }
        }

        std::vector<std::size_t> out;
        for (std::size_t i = 0; i < processes_.size(); ++i)
            if (processes_[i].request && !can[i])
                out.push_back(i);
        return out;
    }

    // A value that nobody received is a mistake, unless its receiver was meant to crash, has skipped, or still waits
    // for what another one skipped.
    void findUnread() {
        for (const auto &object : objects_) {
            const auto excused = [&](std::size_t holder) {
                const auto &process = processes_[holder];
                const bool  waits   = process.state != State::ended;
                if (waits && object.receivers.contains(holder))
                    return true;
                return (waits || process.plan.expect_crash || process.skipped) && !object.senders.contains(holder);
            };
            if (!object.queue.empty() && std::ranges::none_of(object.holders, excused))
                issue(fmt::format("team: {} value(s) in channel '{}' were never received", object.queue.size(), object.plan.name));
        }
    }

    // Ending.

    void stopProcesses() {
        // Another process may have failed too, and its message may be on its way.
        const auto arriving = [&] {
            return std::ranges::any_of(processes_, [](const Process &process) { return process.in.partial() && !process.corrupt; });
        };
        const auto patience = Clock::now() + std::chrono::milliseconds(200);
        while (stop_ && Clock::now() < patience)
            if (!pump(arriving() ? patience : Clock::now()) && !arriving())
                break;

        // From here on, everything that ends does so because of this.
        stopping_ = true;
        hub_.stopProcesses();
        const auto limit = Clock::now() + cleanup_time;
        while (!hub_.processesGone() && Clock::now() < limit)
            pump(std::min(limit, Clock::now() + std::chrono::milliseconds(20)));
        if (hub_.processesGone())
            return;
        for (const auto &process : processes_)
            if (process.state != State::ended)
                issue(fmt::format("[{}] was stopped, but its process may still be running", process.plan.name));
        if (std::ranges::all_of(processes_, [](const Process &process) { return process.state == State::ended; }))
            issue("team: a program that one of its functions started was stopped, but may still be running");
    }

    void report() {
        if (issues_ == 0) {
            for (const auto &process : processes_) {
                if (!process.skipped)
                    continue;
                hub_.send(test_, frame(Message{.op = Op::skip, .text = fmt::format("[{}] {}", process.plan.name, process.skip_reason)}));
                break;
            }
        }
        hub_.send(test_, frame(Message{.op = Op::done, .object = issues_}));

        // The test may not be reading. What it got so far stays readable after this process is gone.
        const auto limit = Clock::now() + cleanup_time;
        while (!hub_.sent(test_) && Clock::now() < limit)
            (void)hub_.wait(limit);
    }

    // The test is gone, so nobody needs a result.
    [[noreturn]] void abandon() {
        hub_.stopProcesses();
        hub_.end();
    }

    Hub                  hub_;
    std::size_t          test_;
    std::size_t          first_ = 0; // The first process's place in the hub.
    FrameBuffer          in_;
    std::vector<Process> processes_;
    std::vector<Object>  objects_;
    Clock::time_point    deadline_;
    std::int64_t         timeout_  = 0;
    std::uint64_t        requests_ = 0;
    std::uint32_t        issues_   = 0;
    bool                 stop_     = false; // A result is certain.
    bool                 stopping_ = false;
};

} // namespace

void runSupervisor(Stream stream) { Supervisor(std::move(stream)).main(); }

} // namespace gentest::detail::team
