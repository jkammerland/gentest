#include "../runner_case_invoker.h"
#include "../temporary_directory_internal.h"
#include "gentest/detail/runtime_context.h"
#include "gentest/team.h"
#include "team.h"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fmt/format.h>
#include <future>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

namespace gentest::detail::team {
namespace {

// This process's side of the channel to its supervisor.
class Member {
  public:
    explicit Member(Stream stream) : stream_(std::move(stream)) {}

    [[noreturn]] void run();

    auto request(Op op, std::uint32_t object, Bytes value, const std::source_location &loc) -> Message;
    void failure(std::string_view text, std::string_view file, unsigned line);
    void log(std::string_view text);
    void misuse(const std::string &text, const std::source_location &loc);

    [[noreturn]] void crash();
    // End without unwinding. The supervisor has the reason already.
    [[noreturn]] void giveUp();

  private:
    void               send(const Message &message);
    [[nodiscard]] auto receive() -> Message;
    [[noreturn]] void  loseConnection();
    [[noreturn]] void  fail(std::uint32_t failures);
    void               callFunction();
    void               finish(Return how, std::string reason = {});

    // Whether this is a copy made with fork(). It shares the channel, but must not speak for the process.
    [[nodiscard]] auto copied() const -> bool { return processId() != process_; }

    // The noexcept hook of a program that was built without exceptions.
    static void afterFatalCheck(void *member) noexcept;

    Stream                stream_;
    FrameBuffer           in_;
    std::mutex            sending_;
    const std::thread::id owner_       = std::this_thread::get_id();
    const std::int64_t    process_     = processId();
    std::uint32_t         failures_    = 0;
    bool                  copy_failed_ = false;
    FailureKind           kind_        = FailureKind::found;
    Message               begin_;
    const Function       *function_ = nullptr;
};

Member *member = nullptr;

// Write what the function left in its own streams too, as the end of any process does. Another thread can hold one for
// as long as it reads from it, so this has a limit.
void flushEverything() {
    flushOutput();
    try {
        std::packaged_task<void()> flush([] { (void)std::fflush(nullptr); });
        const auto                 done = flush.get_future();
        std::thread(std::move(flush)).detach();
        (void)done.wait_for(std::chrono::seconds(1));
    } catch (const std::system_error &) {
        // The system has no thread left for it.
        return;
    }
}

void Member::loseConnection() {
    // The test or its supervisor is gone, so nobody can use a result.
    (void)std::fputs("gentest: a process of a team lost its test\n", stderr);
    endNow(1);
}

void Member::send(const Message &message) {
    const auto      bytes = frame(message);
    std::lock_guard lock(sending_);
    if (!stream_.write(bytes, Clock::time_point::max()))
        loseConnection();
}

auto Member::receive() -> Message {
    for (;;) {
        if (auto message = in_.next<Message>())
            return std::move(*message);
        if (in_.broken() || stream_.read(in_, Clock::time_point::max()) != Stream::Read::data)
            loseConnection();
    }
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the order of append_failure().
void Member::failure(std::string_view text, std::string_view file, unsigned line) {
    // Its status tells the process that made it, as in any other test.
    if (copied()) {
        copy_failed_ = true;
        (void)std::fputs(fmt::format("[{}, in a copy made with fork()] {}\n", begin_.name, text).c_str(), stderr);
        return;
    }
    Message message{.op     = Op::failure,
                    .object = static_cast<std::uint32_t>(kind_),
                    .line   = line,
                    .text   = std::string(text.substr(0, max_text))};
    if (text.size() > max_text)
        message.text += fmt::format("... ({} more bytes)", text.size() - max_text);
    message.file = file;
    ++failures_;
    send(message);
}

void Member::log(std::string_view text) {
    if (!copied())
        send({.op = Op::log, .text = std::string(text.substr(0, max_text))});
}

void Member::misuse(const std::string &text, const std::source_location &loc) {
    const auto previous = std::exchange(kind_, FailureKind::other);
    record_failure(loc.line() == 0 ? fmt::format("team: {}", text) : failure_text("team", loc, text), loc);
    kind_ = previous;
}

auto Member::request(Op op, std::uint32_t object, Bytes value, const std::source_location &loc) -> Message {
    if (copied()) {
        (void)std::fputs("gentest: fatal: a copy made with fork() can't use the events, channels and barriers of its team\n", stderr);
        std::abort();
    }
    if (std::this_thread::get_id() != owner_) {
        // The thread that runs the function may be waiting, so this thread can't use its test context.
        const auto text = failure_text("team", loc,
                                       "an event, channel or barrier was used from another thread. Hand the value to the thread that runs "
                                       "the function");
        send({.op     = Op::failure,
              .object = static_cast<std::uint32_t>(FailureKind::other),
              .line   = loc.line(),
              .text   = text,
              .file   = trim_source_path(loc.file_name())});
        fail(failures_ + 1);
    }
    if (value.size() > max_value) {
        misuse(fmt::format("a value of {} bytes can't be sent. The limit is 16 MiB", value.size()), loc);
        giveUp();
    }

    send({.op = op, .object = object, .where = loc_to_string(loc), .value = std::move(value)});
    auto answer = receive();
    if (answer.op == Op::refused)
        misuse(answer.text, loc);
    return answer;
}

void Member::finish(Return how, std::string reason) {
    // The supervisor can stop this process as soon as it knows.
    flushOutput();
    send({.op = Op::returned, .object = failures_, .line = static_cast<std::uint32_t>(how), .text = std::move(reason)});
}

// The end of this process would close what others are connected to, and they would fail because of that. So stay until
// all of them have been stopped.
void Member::fail(std::uint32_t failures) {
    // A flush that waits for a stream keeps the list of all streams locked, and the counters go through that list too.
    saveCoverage();
    flushEverything();
    send({.op = Op::returned, .object = failures, .line = static_cast<std::uint32_t>(Return::failed)});

    // The thread that runs the function may still use the other buffer.
    FrameBuffer ignored;
    while (stream_.read(ignored, Clock::time_point::max()) == Stream::Read::data) {}
    endNow(1);
}

void Member::giveUp() {
    if (copied())
        endNow(1);
    finish_fatal_temporary_directories();
    fail(failures_);
}

void Member::crash() {
    if (!copied())
        send({.op = Op::crash, .object = failures_});
    endAsCrash();
}

void Member::afterFatalCheck(void *member) noexcept {
    auto      &self    = *static_cast<Member *>(member);
    const auto context = current_test();
    if (!self.copied() && self.failures_ == 0 && context && context->runtime_skip_requested.load(std::memory_order_relaxed)) {
        finish_fatal_temporary_directories();
        self.finish(Return::skipped, context->runtime_skip_reason);
        endNow(0);
    }
    self.giveUp();
}

void Member::callFunction() {
    const auto previous = install_context_noexceptions_fatal_hook({.hook = &afterFatalCheck, .user_data = this});
    function_->entry(begin_.value);
    restore_context_noexceptions_fatal_hook(previous);
}

void Member::run() {
    send({.op = Op::hello, .text = programIdentity()});
    begin_    = receive();
    function_ = findFunction(begin_.object);

    // Run the function as the runner runs a test, with a context of its own.
    Case test{};
    test.name = begin_.name;
    test.fn   = [](void *self) { static_cast<Member *>(self)->callFunction(); };
    if (!function_ || function_->text != begin_.text) {
        kind_ = FailureKind::other;
        failure("this function isn't in the restarted program. A library that is loaded after main() starts can't add one", {}, 0);
        giveUp();
    }
    const auto result = runner::invoke_case_once(test, this, BenchPhase::None, runner::UnhandledExceptionPolicy::RecordAsFailure);

    // The process still uses the temporary directories, and runs the exit handlers.
    using runner::InvokeException;
    if (copied())
        endNow(copy_failed_ || result.exception != InvokeException::None ? 1 : 0);

    // An assertion that code under test threw itself has not been recorded.
    const bool threw = result.exception != InvokeException::None && result.exception != InvokeException::Skip;
    if (threw && failures_ == 0)
        failure(result.message, {}, 0);
    for (const auto &issue : finishTemporaryDirectories(result.ctxinfo->temporary_directories, failures_ != 0, test.name))
        failure(issue, {}, 0);

    if (result.exception == InvokeException::None) {
        finish(Return::finished);
        // Run the exit handlers, but not the rest of main(): that belongs to the test run.
        std::exit(0);
    }

    // Without exceptions, the function's locals are still there. An exit handler must not see them, or call them leaks.
    if (result.exception == InvokeException::Skip && failures_ == 0) {
        finish(Return::skipped, result.ctxinfo->runtime_skip_reason);
        endNow(0);
    }
    fail(failures_);
}

auto active() -> Member & {
    if (!member)
        fail_without_active_context("team request");
    return *member;
}

} // namespace

void runMember(Stream stream) {
    // Exit handlers can still use it, and it must outlive every thread of the function.
    member = new Member(std::move(stream));
    member->run();
}

void forwardFailure(std::string_view text, std::string_view file, unsigned line) {
    if (member)
        member->failure(text, file, line);
}

auto forwardLog(std::string_view text) -> bool {
    if (member)
        member->log(text);
    return member != nullptr;
}

auto rejectInTeamProcess(std::string_view what, const std::source_location &loc) -> bool {
    if (!member)
        return false;
    member->misuse(fmt::format("{} belongs in the test, not in a function of its team", what), loc);
    return true;
}

auto inTeamProcess() noexcept -> bool { return member != nullptr; }

void setEvent(std::uint32_t id, Bytes value, const std::source_location &loc) {
    (void)active().request(Op::set, id, std::move(value), loc);
}

auto waitEvent(std::uint32_t id, const std::source_location &loc) -> Bytes { return active().request(Op::wait, id, {}, loc).value; }

void sendValue(std::uint32_t id, Bytes value, const std::source_location &loc) {
    (void)active().request(Op::send, id, std::move(value), loc);
}

auto receiveValue(std::uint32_t id, const std::source_location &loc) -> std::optional<Bytes> {
    auto answer = active().request(Op::receive, id, {}, loc);
    if (answer.op == Op::empty)
        return std::nullopt;
    return std::move(answer.value);
}

void closeChannel(std::uint32_t id, const std::source_location &loc) { (void)active().request(Op::close, id, {}, loc); }

void arriveAndWait(std::uint32_t id, const std::source_location &loc) { (void)active().request(Op::arrive, id, {}, loc); }

void rejectValue(const std::source_location &loc) {
    active().misuse("a value did not arrive as it was sent. Does its type depend on something that differs between processes?", loc);
    active().giveUp();
}

void rejectArguments() {
    active().misuse("an argument did not arrive as it was sent. Does its type depend on something that differs between processes?", {});
    active().giveUp();
}

void rejectDepth(const std::source_location &loc) {
    active().misuse(fmt::format("a value can nest up to {} levels of structs and containers", max_depth), loc);
    active().giveUp();
}

} // namespace gentest::detail::team

namespace gentest {

void crash() {
    if (detail::team::member)
        detail::team::member->crash();
    (void)std::fputs("gentest: fatal: gentest::crash() works only in the functions that were added to a team\n", stderr);
    std::abort();
}

} // namespace gentest
