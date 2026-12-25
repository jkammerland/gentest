#if defined(_WIN32) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <atomic>
#include <condition_variable>
#include <gentest/notification_native.h>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace gentest {
namespace {
using namespace std::chrono_literals;
using Clock                = WatchdogModel::Clock;
using Handle               = NativeNotificationHandle;
constexpr int disconnected = -1;
constexpr int ioError      = -2;

// Endpoints are always nonblocking. Zero bytes means backpressure or no
// available input. No other thread may read or write the same direction.
#ifdef _WIN32
constexpr Handle invalid = nullptr;
void             check(bool ok, const char *what) {
    if (!ok)
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), what);
}

void release(Handle value) noexcept {
    if (value)
        CloseHandle(value);
}

void configure(Handle value) {
    DWORD mode = PIPE_READMODE_BYTE | PIPE_NOWAIT;
    check(SetNamedPipeHandleState(value, &mode, nullptr, nullptr), "set nonblocking notification mode");
    check(SetHandleInformation(value, HANDLE_FLAG_INHERIT, 0), "protect notification pipe");
}

int transfer(Handle value, std::span<std::byte> bytes, bool send) noexcept {
    DWORD      count{};
    const auto length = static_cast<DWORD>(bytes.size());
    if (send ? WriteFile(value, bytes.data(), length, &count, nullptr) : ReadFile(value, bytes.data(), length, &count, nullptr))
        return static_cast<int>(count);
    switch (GetLastError()) {
    // The same code means an empty pipe when reading and a closed peer when
    // writing. A full pipe accepts a short write instead of failing.
    case ERROR_NO_DATA: return send ? disconnected : 0;
    case ERROR_BROKEN_PIPE:
    case ERROR_PIPE_NOT_CONNECTED: return disconnected;
    default: return ioError;
    }
}

// A PIPE_NOWAIT handle has no readiness to wait for.
void awaitReady(Handle, bool) noexcept { std::this_thread::sleep_for(1ms); }

class Process {
  public:
    explicit Process(HANDLE handle) {
        if (!handle || handle == INVALID_HANDLE_VALUE || GetProcessId(handle) == 0 || GetProcessId(handle) == GetCurrentProcessId())
            throw std::invalid_argument("expected another process handle");
        check(DuplicateHandle(GetCurrentProcess(), handle, GetCurrentProcess(), &process_, SYNCHRONIZE | PROCESS_TERMINATE, FALSE, 0),
              "retain watchdog process");
    }
    Process(const Process &)            = delete;
    Process &operator=(const Process &) = delete;
    ~Process() { release(process_); }

    bool exited() const {
        const auto result = WaitForSingleObject(process_, 0);
        check(result != WAIT_FAILED, "observe watchdog process");
        return result == WAIT_OBJECT_0;
    }
    bool terminate() const noexcept { return TerminateProcess(process_, 1) != FALSE; }

  private:
    HANDLE process_{};
};
#else
constexpr Handle invalid = -1;
void             check(bool ok, const char *what) {
    if (!ok)
        throw std::system_error(errno, std::generic_category(), what);
}

void release(Handle value) noexcept {
    if (value != invalid)
        ::close(value);
}

void configure(Handle value) {
    check(::fcntl(value, F_SETFD, FD_CLOEXEC) != -1, "protect notification socket");
#ifdef SO_NOSIGPIPE
    const int enabled = 1;
    check(::setsockopt(value, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) == 0, "disable notification SIGPIPE");
#endif
}

int transfer(Handle value, std::span<std::byte> bytes, bool send) noexcept {
#ifdef MSG_NOSIGNAL
    constexpr int flags = MSG_DONTWAIT | MSG_NOSIGNAL;
#else
    constexpr int flags = MSG_DONTWAIT;
#endif
    // An interrupted final receive says nothing about the queued bytes.
    // Only EAGAIN/EWOULDBLOCK can mark the end of the drain after exit.
    ssize_t count{};
    do {
        count = send ? ::send(value, bytes.data(), bytes.size(), flags) : ::recv(value, bytes.data(), bytes.size(), MSG_DONTWAIT);
    } while (count < 0 && errno == EINTR);
    if (count < 0)
        return errno == EAGAIN || errno == EWOULDBLOCK ? 0 : ioError;
    return count == 0 ? disconnected : static_cast<int>(count);
}

// Resume as soon as the peer reads or writes. The bound lets the caller check
// its deadlines, process and stop flag.
void awaitReady(Handle value, bool send) noexcept {
    pollfd descriptor{.fd = value, .events = static_cast<short>(send ? POLLOUT : POLLIN), .revents = 0};
    (void)::poll(&descriptor, 1, 1);
}

class Process {
  public:
    explicit Process(int pid) : pid_(pid) {
        struct sigaction action{};
        check(::sigaction(SIGCHLD, nullptr, &action) == 0, "inspect SIGCHLD");
        if (pid <= 0 || pid == ::getpid() || action.sa_handler == SIG_IGN ||
            (static_cast<unsigned>(action.sa_flags) & static_cast<unsigned>(SA_NOCLDWAIT)) != 0)
            throw std::invalid_argument("expected a waitable child");
        (void)exited();
    }

    // WNOWAIT keeps even an exited child pinned until its owner reaps it.
    bool exited() const {
        siginfo_t info{};
        while (::waitid(P_PID, static_cast<id_t>(pid_), &info, WEXITED | WNOHANG | WNOWAIT) != 0)
            check(errno == EINTR, "observe watchdog child");
        return info.si_pid == pid_;
    }
    bool terminate() const noexcept { return ::kill(pid_, SIGKILL) == 0; }

  private:
    int pid_;
};
#endif
} // namespace

NativeNotificationEndpoint::NativeNotificationEndpoint(Handle inherited) : handle_(inherited) {
    try {
        configure(handle_);
    } catch (...) {
        release(handle_);
        throw;
    }
}

NativeNotificationEndpoint::~NativeNotificationEndpoint() { release(handle_); }
NativeNotificationEndpoint::NativeNotificationEndpoint(NativeNotificationEndpoint &&other) noexcept
    : handle_(std::exchange(other.handle_, invalid)) {}
NativeNotificationEndpoint &NativeNotificationEndpoint::operator=(NativeNotificationEndpoint &&other) noexcept {
    if (this != &other) {
        release(handle_);
        handle_ = std::exchange(other.handle_, invalid);
    }
    return *this;
}

NativeNotificationChannel NativeNotificationChannel::create() {
#ifdef _WIN32
    // Open both ends locally before exposing either handle. A competing client
    // cannot be accepted as our producer, even if it guesses the pipe name.
    static std::atomic_uint64_t serial{};
    const auto name   = LR"(\\.\pipe\gentest-notify-)" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++serial);
    auto       server = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                         PIPE_TYPE_BYTE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 4096, 65536, 0, nullptr);
    check(server != INVALID_HANDLE_VALUE, "create notification pipe");
    NativeNotificationEndpoint monitor(server);
    auto                       client = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                                    SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    check(client != INVALID_HANDLE_VALUE, "open notification pipe");
    NativeNotificationEndpoint producer(client);
    ULONG                      pid{};
    check(GetNamedPipeClientProcessId(server, &pid), "verify notification pipe peer");
    if (pid != GetCurrentProcessId())
        throw std::runtime_error("unexpected notification pipe peer");
    return {.producer = std::move(producer), .monitor = std::move(monitor)};
#else
    std::array<int, 2> sockets{};
#ifdef SOCK_CLOEXEC
    constexpr int type = SOCK_STREAM | SOCK_CLOEXEC;
#else
    constexpr int type = SOCK_STREAM;
#endif
    check(::socketpair(AF_UNIX, type, 0, sockets.data()) == 0, "create notification sockets");
    NativeNotificationEndpoint producer;
    try {
        producer = NativeNotificationEndpoint(sockets[0]);
    } catch (...) {
        release(sockets[1]);
        throw;
    }
    return {.producer = std::move(producer), .monitor = NativeNotificationEndpoint(sockets[1])};
#endif
}

namespace {
// A little-endian 16-bit length frames the unchanged versioned wire record.
// Values below the minimum record length are reserved for terminal messages.
constexpr unsigned acknowledged = 0;
constexpr unsigned overloaded   = 1;
constexpr unsigned rejected     = 2;

std::array<std::byte, 2> prefix(unsigned size) noexcept {
    return {static_cast<std::byte>(size & 255U), static_cast<std::byte>(size >> 8U)};
}

// Both directions reserve their capacity before starting a worker. Queue
// operations run under the owner's lock, which never covers I/O or callbacks.
class Records {
  public:
    explicit Records(std::size_t capacity) : records_(capacity) {}
    bool empty() const noexcept { return size_ == 0; }
    bool full() const noexcept { return size_ == records_.size(); }
    bool hasCapacity() const noexcept { return size_ <= records_.size() / 2; }
    bool push(const EncodedNotification &record) noexcept {
        if (full())
            return false;
        records_[(first_ + size_) % records_.size()] = record;
        ++size_;
        return true;
    }
    EncodedNotification pop() noexcept {
        auto record = records_[first_];
        first_      = (first_ + 1) % records_.size();
        --size_;
        return record;
    }

  private:
    std::vector<EncodedNotification> records_;
    std::size_t                      first_{};
    std::size_t                      size_{};
};

void validate(Handle endpoint, ProducerIdentity producer, std::size_t capacity) {
    if (endpoint == invalid || producer.id == 0 || producer.generation == 0 || capacity == 0)
        throw std::invalid_argument("invalid native notification configuration");
}
} // namespace

struct NativeNotificationSink::State {
    NativeNotificationEndpoint endpoint;
    ProducerIdentity           producer;
    std::mutex                 mutex;
    std::condition_variable    changed;
    Records                    pending;
    std::uint64_t              sequence{};
    std::size_t                awaitingCapacity{};
    std::atomic<NotifyResult>  result{NotifyResult::accepted};
    std::atomic<bool>          abort{};
    bool                       closing{}, stop{};
    bool                       done{};
    std::thread                writer;

    State(NativeNotificationEndpoint input, ProducerIdentity identity, std::size_t limit)
        : endpoint(std::move(input)), producer(identity), pending(limit) {}

    // fork() copies this state without its writer, and possibly with the mutex
    // locked by it. Check this before taking the lock.
#ifdef _WIN32
    bool forked() const noexcept { return false; }
#else
    const pid_t creator = ::getpid();
    bool        forked() const noexcept { return creator != ::getpid(); }
#endif

    void fail(NotifyResult error) noexcept {
        auto expected = NotifyResult::accepted;
        result.compare_exchange_strong(expected, error);
    }

    bool writeAll(std::span<std::byte> bytes) noexcept {
        while (!bytes.empty() && !abort) {
            const auto sent = transfer(endpoint.get(), bytes, true);
            if (sent < 0)
                return false;
            if (sent == 0)
                awaitReady(endpoint.get(), true);
            bytes = bytes.subspan(static_cast<std::size_t>(sent));
        }
        return bytes.empty();
    }

    bool drain() {
        for (;;) {
            EncodedNotification record;
            {
                std::unique_lock lock(mutex);
                changed.wait(lock, [&] { return !pending.empty() || closing || result != NotifyResult::accepted; });
                if (pending.empty())
                    break;
                record = pending.pop();
                if (awaitingCapacity != 0 && pending.hasCapacity())
                    changed.notify_all();
            }
            auto length = prefix(static_cast<unsigned>(record.size));
            if (!writeAll(length) || !writeAll(std::span(record.bytes).first(record.size)))
                return false;
        }
        const auto status   = result.load();
        auto       terminal = prefix(status == NotifyResult::accepted         ? acknowledged
                                     : status == NotifyResult::queue_overflow ? overloaded
                                                                              : rejected);
        return writeAll(terminal);
    }

    void run() noexcept {
        try {
            if (!drain())
                fail(NotifyResult::transport_error);
        } catch (...) { fail(NotifyResult::resource_exhausted); }
        std::lock_guard lock(mutex);
        endpoint = {};
        done     = true;
        changed.notify_all();
    }
};

NativeNotificationSink::NativeNotificationSink(std::unique_ptr<State> state) : state_(std::move(state)) {}
NativeNotificationSink::~NativeNotificationSink() {
    if (state_->forked()) {
        // The thread cannot be joined and its mutex and condition variable cannot
        // be destroyed. Close this copy of the endpoint and abandon the rest.
        state_->endpoint                = {};
        [[maybe_unused]] auto *orphaned = state_.release();
        return;
    }
    (void)close();
}

std::shared_ptr<NativeNotificationSink> NativeNotificationSink::attach(NativeNotificationEndpoint endpoint, ProducerIdentity producer,
                                                                       std::size_t queueCapacity) {
    validate(endpoint.get(), producer, queueCapacity);
    auto sink = std::shared_ptr<NativeNotificationSink>(
        new NativeNotificationSink(std::make_unique<State>(std::move(endpoint), producer, queueCapacity)));
    sink->state_->writer = std::thread(&State::run, sink->state_.get());
    return sink;
}

NotifyResult NativeNotificationSink::submit(const Notification &notification) noexcept {
    auto &state = *state_;
    if (state.forked())
        return NotifyResult::transport_error;
    std::lock_guard lock(state.mutex);
    if (state.closing || state.done)
        return NotifyResult::closed;
    if (state.result != NotifyResult::accepted)
        return state.result;

    auto record = notification;
    if (record.producer != state.producer || record.sequence != 0)
        state.fail(NotifyResult::invalid_record);
    else {
        record.sequence = ++state.sequence;
        EncodedNotification encoded;
        const auto          result = encodeNotification(record, encoded);
        if (result != NotifyResult::accepted)
            state.fail(result);
        else if (!state.pending.push(encoded))
            state.fail(NotifyResult::queue_overflow);
    }
    state.changed.notify_all();
    return state.result;
}

void NativeNotificationSink::onError(NotifyResult result) noexcept {
    if (state_->forked())
        return;
    std::lock_guard lock(state_->mutex);
    if (!state_->closing && !state_->done) {
        state_->fail(result);
        state_->changed.notify_all();
    }
}

bool NativeNotificationSink::awaitCapacity(std::chrono::milliseconds limit) noexcept {
    auto &state = *state_;
    if (state.forked())
        return true;
    std::unique_lock lock(state.mutex);
    ++state.awaitingCapacity;
    const bool available = state.changed.wait_for(
        lock, limit, [&] { return state.pending.hasCapacity() || state.done || state.result != NotifyResult::accepted; });
    --state.awaitingCapacity;
    return available;
}

NotifyResult NativeNotificationSink::status() const noexcept {
    return state_->forked() ? NotifyResult::transport_error : state_->result.load();
}

bool NativeNotificationSink::stopRequested() const noexcept {
    auto &state = *state_;
    if (state.forked())
        return true;
    std::lock_guard lock(state.mutex);
    if (!state.done && !state.stop) {
        std::array<std::byte, 1> byte{};
        const auto               count = transfer(state.endpoint.get(), byte, false);
        if (count < 0) {
            state.fail(NotifyResult::transport_error);
            state.changed.notify_all();
        }
        state.stop = count != 0;
    }
    // A failed writer has closed its endpoint, or will once the queue drains.
    // No stop byte can arrive then, so the failure itself has to end the work.
    return state.stop || state.result != NotifyResult::accepted;
}

bool NativeNotificationSink::close(std::chrono::milliseconds timeout) noexcept {
    auto &state = *state_;
    if (state.forked())
        return false;
    if (state.writer.joinable()) {
        std::unique_lock lock(state.mutex);
        state.closing = true;
        state.changed.notify_all();
        if (!state.changed.wait_for(lock, timeout, [&] { return state.done; })) {
            state.fail(NotifyResult::transport_error);
            state.abort = true;
        }
        lock.unlock();
        state.writer.join();
    }
    return state.result == NotifyResult::accepted;
}

namespace {
// The longest wait for a callback to return while the observer queue is full. It
// also bounds how late a deadline can be enforced.
constexpr auto observerWait = 250ms;

class Dispatcher {
  public:
    Dispatcher(std::shared_ptr<NotificationObserver> observer, std::size_t capacity)
        : observer_(std::move(observer)), queue_(observer_ ? capacity : 0) {
        if (observer_)
            worker_ = std::thread(&Dispatcher::run, this);
    }
    Dispatcher(const Dispatcher &)            = delete;
    Dispatcher &operator=(const Dispatcher &) = delete;
    ~Dispatcher() { close(nullptr); }

    // Wait for a slow callback, so that the full transport and the runner's own
    // wait slow the producer down. Only a callback that blocks fails observation.
    bool post(const EncodedNotification &record) {
        if (!observer_)
            return true;
        std::unique_lock lock(mutex_);
        if (queue_.full()) {
            waited_ = true;
            drained_.wait_for(lock, observerWait, [&] { return failed_ || !queue_.full(); });
        }
        if (failed_ || !queue_.push(record))
            return false;
        changed_.notify_one();
        return true;
    }

    bool failed() const noexcept { return failed_; }

    // Whether a record had to wait for a callback.
    bool waited() {
        std::lock_guard lock(mutex_);
        return waited_;
    }

    void close(const WatchdogFailure *failure) {
        if (!worker_.joinable())
            return;
        {
            std::lock_guard lock(mutex_);
            failure_ = failure;
            done_    = true;
            changed_.notify_one();
        }
        worker_.join();
    }

  private:
    void run() noexcept {
        try {
            for (;;) {
                EncodedNotification record;
                {
                    std::unique_lock lock(mutex_);
                    changed_.wait(lock, [&] { return !queue_.empty() || done_; });
                    if (queue_.empty())
                        break;
                    record = queue_.pop();
                }
                drained_.notify_one();
                Notification event;
                if (decodeNotification(record.view(), event) == NotifyResult::accepted)
                    observer_->onNotification(event);
            }
            if (failure_)
                observer_->onExpired(*failure_);
        } catch (...) {
            std::lock_guard lock(mutex_);
            failed_ = true;
            drained_.notify_one();
        }
    }

    std::shared_ptr<NotificationObserver> observer_;
    std::mutex                            mutex_;
    std::condition_variable               changed_;
    std::condition_variable               drained_;
    Records                               queue_;
    std::atomic<bool>                     failed_{};
    bool                                  done_{};
    bool                                  waited_{};
    const WatchdogFailure                *failure_{};
    std::thread                           worker_;
};

class Monitor {
  public:
    Monitor(Handle stream, ProducerIdentity producer, NativeProcessHandle child, WatchdogConfig config, NativeWatchdogOptions options,
            std::shared_ptr<NotificationObserver> observer)
        : stream_(stream), process_(child), producer_(producer), model_(config), options_(options),
          dispatcher_(std::move(observer), options.observerCapacity) {
        if (model_.failure())
            throw std::invalid_argument("invalid watchdog policy");
    }

    NativeWatchdogOutcome run() {
        startup_ = Clock::now() + options_.startupTimeout;
        for (;;) {
            // Check process identity before the final drain. Observing exit
            // after an empty read could race the producer's last write.
            outcome_.processExited = process_.exited();
            bool wouldBlock        = false;
            for (int batch = 0; batch < 64 && !outcome_.transportClosed; ++batch) {
                enforce(Clock::now());
                if (!receive()) {
                    wouldBlock = true;
                    break;
                }
            }
            const auto now = Clock::now();
            enforce(now);
            // Waiting for a slow observer can cause the other failures too.
            if (outcome_.failure && !stopping_ && outcome_.failure->code != WatchdogFailureCode::observation_failure &&
                !outcome_.failure->detail.empty() && dispatcher_.waited())
                outcome_.failure->detail += "; the notification observer had fallen behind";

            if (outcome_.processExited && (outcome_.transportClosed || wouldBlock)) {
                if (!outcome_.subjectsFinished || !outcome_.cleanupAcknowledged || !outcome_.transportClosed)
                    fail(WatchdogFailureCode::process_exited, "child exited before notification cleanup");
                break;
            }
            if (outcome_.failure) {
                if (!stopping_) {
                    stopping_ = now;
                    std::array<std::byte, 1> stop{std::byte{1}};
                    outcome_.stopRequested = !outcome_.transportClosed && transfer(stream_, stop, true) == 1;
                }
                if (!outcome_.processExited && !outcome_.killSent && now - *stopping_ >= options_.shutdownGrace)
                    outcome_.killSent = process_.terminate();
                if (now - *stopping_ >= options_.shutdownCutoff) {
                    outcome_.shutdownTimedOut = true;
                    break;
                }
            }
            // A closed or failed stream stays ready, so waiting on it would spin.
            if (outcome_.transportClosed || (wouldBlock && outcome_.failure))
                std::this_thread::sleep_for(1ms);
            else if (wouldBlock)
                awaitReady(stream_, false);
        }
        dispatcher_.close(outcome_.failure ? &*outcome_.failure : nullptr);
        if (dispatcher_.failed())
            fail(WatchdogFailureCode::observation_failure, "notification observer threw");
        return std::move(outcome_);
    }

  private:
    void fail(WatchdogFailureCode code, const char *detail) {
        if (!outcome_.failure)
            outcome_.failure = WatchdogFailure{.code = code, .producer = producer_, .detail = detail};
    }

    void enforce(Clock::time_point now) {
        if (outcome_.failure)
            return;
        if (!work_ && now >= startup_)
            fail(WatchdogFailureCode::inactivity, "no subject started before startup deadline");
        else if (work_ && !cleanup_ && now >= *work_)
            fail(WatchdogFailureCode::inactivity, "work deadline expired");
        else if (cleanup_ && now >= *cleanup_)
            fail(WatchdogFailureCode::shutdown_timeout, "cleanup deadline expired");
        else if (model_.advance(now) == WatchdogResult::failed)
            outcome_.failure = model_.failure();
        else if (dispatcher_.failed())
            fail(WatchdogFailureCode::observation_failure, "notification observer threw");
    }

    // Retain partial length and payload reads across iterations. The receive
    // loop has a fixed budget so even a continuously writable child is bounded.
    bool receive() {
        auto       bytes    = readingLength_ ? std::span<std::byte>(length_) : std::span(record_.bytes).first(record_.size);
        const auto received = transfer(stream_, bytes.subspan(offset_), false);
        if (received < 0) {
            outcome_.transportClosed = received == disconnected;
            if (received == ioError || !outcome_.cleanupAcknowledged || offset_ != 0 || !readingLength_)
                fail(WatchdogFailureCode::transport_error, "notification stream ended without a complete cleanup acknowledgment");
            return false;
        }
        if (received == 0)
            return false;
        offset_ += static_cast<std::size_t>(received);
        if (offset_ != bytes.size())
            return true;
        offset_ = 0;

        if (readingLength_) {
            const auto size = std::to_integer<unsigned>(length_[0]) | (std::to_integer<unsigned>(length_[1]) << 8U);
            if (outcome_.cleanupAcknowledged)
                fail(WatchdogFailureCode::invalid_record, "record after cleanup acknowledgment");
            else if (size == acknowledged) {
                outcome_.cleanupAcknowledged = true;
                if (!outcome_.subjectsFinished)
                    fail(WatchdogFailureCode::transport_error, "producer closed before subjects finished");
            } else if (size == overloaded)
                fail(WatchdogFailureCode::producer_overload, "producer queue overflow");
            else if (size == rejected)
                fail(WatchdogFailureCode::transport_error, "producer rejected a notification");
            else if (size > notificationRecordLimit)
                fail(WatchdogFailureCode::invalid_record, "notification frame too large");
            else {
                record_.size   = size;
                readingLength_ = false;
            }
            return true;
        }

        readingLength_ = true;
        if (outcome_.failure)
            return true;
        Notification event;
        if (decodeNotification(record_.view(), event) != NotifyResult::accepted || event.producer != producer_) {
            fail(WatchdogFailureCode::invalid_record, "invalid notification or producer identity");
            return true;
        }

        const auto now = Clock::now();
        enforce(now);
        if (outcome_.failure)
            return true;
        const auto result = model_.accept(event, now);
        if (result == WatchdogResult::failed)
            outcome_.failure = model_.failure();
        else if (result == WatchdogResult::accepted) {
            if (!work_)
                work_ = now + options_.workTimeout;
            outcome_.subjectsFinished = model_.activeSubjects() == 0;
            if (outcome_.subjectsFinished)
                cleanup_ = now + options_.cleanupTimeout;
            else
                cleanup_.reset();
            if (!dispatcher_.post(record_))
                fail(WatchdogFailureCode::observation_failure, "notification observer queue overflow or exception");
        }
        return true;
    }

    Handle                           stream_;
    Process                          process_;
    ProducerIdentity                 producer_;
    WatchdogModel                    model_;
    NativeWatchdogOptions            options_;
    Dispatcher                       dispatcher_;
    NativeWatchdogOutcome            outcome_;
    Clock::time_point                startup_{};
    std::optional<Clock::time_point> work_, cleanup_, stopping_;
    std::array<std::byte, 2>         length_{};
    EncodedNotification              record_;
    bool                             readingLength_{true};
    std::size_t                      offset_{};
};
} // namespace

NativeWatchdogOutcome monitorNativeProcess(NativeNotificationEndpoint endpoint, NativeProcessHandle process, ProducerIdentity producer,
                                           WatchdogConfig config, NativeWatchdogOptions options,
                                           std::shared_ptr<NotificationObserver> observer) {
    validate(endpoint.get(), producer, options.observerCapacity);
    // Keep additions to the monotonic clock representable on every backend.
    const auto valid = [](auto duration) { return duration > 0ms && duration <= std::chrono::hours(24 * 365); };
    if (!valid(options.startupTimeout) || !valid(options.workTimeout) || !valid(options.cleanupTimeout) || options.shutdownGrace < 0ms ||
        options.shutdownGrace >= options.shutdownCutoff || !valid(options.shutdownCutoff))
        throw std::invalid_argument("invalid native watchdog deadlines");
    return Monitor(endpoint.get(), producer, process, config, options, std::move(observer)).run();
}

} // namespace gentest
