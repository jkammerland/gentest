#pragma once

// Included after the scheduler and continuation declarations in async.h.
namespace gentest::async {

class operation_cancelled : public std::exception {
  public:
    [[nodiscard]] auto what() const noexcept -> const char * override { return "asynchronous operation cancelled"; }
};

} // namespace gentest::async

namespace gentest::detail {

// Report a mistake in how a test uses an async object.
[[noreturn]] inline void async_contract_violation(std::string_view message) {
#if GENTEST_EXCEPTIONS_ENABLED
    throw std::logic_error(std::string(message));
#else
    (void)message;
    std::abort();
#endif
}

// A cancelled wait reports through operation_cancelled, so an explicit stop
// token cannot be honoured without exceptions. The condition is dependent to
// reject only the overloads a translation unit actually uses.
template <typename> inline constexpr bool async_explicit_stop_supported = GENTEST_EXCEPTIONS_ENABLED != 0;

template <typename Tag> constexpr void require_async_explicit_stop_support() noexcept {
    static_assert(async_explicit_stop_supported<Tag>,
                  "gentest::async stop-token overloads require exception support: a cancelled wait throws operation_cancelled");
}

// A wait inherits the stop request of its coroutine. Its own token adds another;
// an empty token shields the wait from both.
class AsyncWaitCancellation {
  public:
    explicit AsyncWaitCancellation(std::optional<std::stop_token> explicit_token = {}) : explicit_(std::move(explicit_token)) {}

    void arm(const AsyncScheduler::WaiterTokenPtr &continuation) {
        if (inherits()) {
            listen(inherited_callback_, continuation->stop_token(), continuation);
        }
        if (explicit_) {
            listen(explicit_callback_, *explicit_, continuation);
        }
    }

    void check() const { report(false); }

    // Ends one wait and reports its cancellation. The callbacks go first, so a
    // late stop request cannot mark a later wait on the same object. It is const
    // because awaiters that wrap a wait can have a const await_resume().
    void finish() const {
        inherited_callback_.reset();
        explicit_callback_.reset();
        const auto cancelled = std::exchange(cancelled_, {});
        report(cancelled && cancelled->load(std::memory_order_acquire));
    }

  private:
    using Callback = std::unique_ptr<std::stop_callback<std::function<void()>>>;

    // Compare rather than ask stop_possible(): that is also false for a token
    // whose stop_source is gone, and such a wait still has to meet a deadline.
    [[nodiscard]] auto inherits() const noexcept -> bool { return !explicit_ || *explicit_ != std::stop_token{}; }

    void listen(Callback &callback, const std::stop_token &token, const AsyncScheduler::WaiterTokenPtr &continuation) {
        if (!token.stop_possible()) {
            return;
        }
        if (!cancelled_) {
            cancelled_ = std::make_shared<std::atomic_bool>(false);
        }

        // Stop callbacks may run on a worker. They only mark cancellation and
        // enqueue a guarded resume; await_resume performs cleanup on the runner.
        callback = std::make_unique<Callback::element_type>(token, [cancelled = cancelled_, continuation]() noexcept {
            cancelled->store(true, std::memory_order_release);
            continuation->post();
        });
    }

    void report(bool cancelled) const {
        const auto *frame   = current_async_frame();
        const bool  stopped = (explicit_ && explicit_->stop_requested()) || (inherits() && frame && frame->stop_token().stop_requested());
        if (cancelled || stopped) {
#if GENTEST_EXCEPTIONS_ENABLED
            throw async::operation_cancelled{};
#else
            std::abort();
#endif
        }
    }

    std::optional<std::stop_token>            explicit_;
    mutable std::shared_ptr<std::atomic_bool> cancelled_;
    mutable Callback                          inherited_callback_;
    mutable Callback                          explicit_callback_;
};

} // namespace gentest::detail
