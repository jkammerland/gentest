#pragma once

// Included after the scheduler and continuation declarations in async.h.
namespace gentest::async {

class operation_cancelled : public std::exception {
  public:
    [[nodiscard]] auto what() const noexcept -> const char * override { return "asynchronous operation cancelled"; }
};

} // namespace gentest::async

namespace gentest::detail {

// A cancelled wait reports through operation_cancelled, so an explicit stop
// token cannot be honoured without exceptions. The condition is dependent to
// reject only the overloads a translation unit actually uses.
template <typename> inline constexpr bool async_explicit_stop_supported = GENTEST_EXCEPTIONS_ENABLED != 0;

template <typename Tag> constexpr void require_async_explicit_stop_support() noexcept {
    static_assert(async_explicit_stop_supported<Tag>,
                  "gentest::async stop-token overloads require exception support: a cancelled wait throws operation_cancelled");
}

class AsyncWaitCancellation {
  public:
    explicit AsyncWaitCancellation(std::optional<std::stop_token> override_token = {}) : override_(std::move(override_token)) {}

    void arm(const AsyncScheduler::WaiterTokenPtr &continuation) {
        const auto token = override_.value_or(continuation->stop_token());
        if (!token.stop_possible()) {
            return;
        }

        // Stop callbacks may run on a worker. They only mark cancellation and
        // enqueue a guarded resume; await_resume performs cleanup on the runner.
        cancelled_ = std::make_shared<std::atomic_bool>(false);
        callback_  = std::make_unique<std::stop_callback<std::function<void()>>>(token, [cancelled = cancelled_, continuation]() noexcept {
            cancelled->store(true, std::memory_order_release);
            continuation->post();
        });
    }

    void check() const { report(false); }

    // Ends one wait and reports its cancellation. The callback goes first, so a
    // late stop request cannot mark a later wait on the same object. It is const
    // because awaiters that wrap a wait can have a const await_resume().
    void finish() const {
        callback_.reset();
        const auto cancelled = std::exchange(cancelled_, {});
        report(cancelled && cancelled->load(std::memory_order_acquire));
    }

  private:
    void report(bool cancelled) const {
        const auto *frame   = current_async_frame();
        const bool  stopped = override_ ? override_->stop_requested() : frame && frame->stop_token().stop_requested();
        if (cancelled || stopped) {
#if GENTEST_EXCEPTIONS_ENABLED
            throw async::operation_cancelled{};
#else
            std::abort();
#endif
        }
    }

    std::optional<std::stop_token>                                     override_;
    mutable std::shared_ptr<std::atomic_bool>                          cancelled_;
    mutable std::unique_ptr<std::stop_callback<std::function<void()>>> callback_;
};

} // namespace gentest::detail
