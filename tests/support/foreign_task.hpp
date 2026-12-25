#pragma once

#include <coroutine>
#include <exception>
#include <utility>

namespace test_support {

// A coroutine type from outside gentest. As in several task libraries, it runs
// by symmetric transfer and lets an exception escape from resume().
class ForeignTask {
  public:
    struct promise_type;

  private:
    using Handle = std::coroutine_handle<promise_type>;

    struct FinalAwaiter {
        [[nodiscard]] auto await_ready() const noexcept -> bool { return false; }
        auto               await_suspend(Handle handle) const noexcept -> std::coroutine_handle<> { return handle.promise().parent; }
        void               await_resume() const noexcept {}
    };

  public:
    struct promise_type {
        std::coroutine_handle<> parent;

        [[nodiscard]] auto get_return_object() -> ForeignTask { return ForeignTask{Handle::from_promise(*this)}; }
        [[nodiscard]] auto initial_suspend() const noexcept -> std::suspend_always { return {}; }
        [[nodiscard]] auto final_suspend() const noexcept -> FinalAwaiter { return {}; }
        void               return_void() const noexcept {}
        void               unhandled_exception() const { std::rethrow_exception(std::current_exception()); }
    };

    ForeignTask(ForeignTask &&other) noexcept : handle_(std::exchange(other.handle_, {})) {}
    ForeignTask(const ForeignTask &)            = delete;
    ForeignTask &operator=(const ForeignTask &) = delete;
    ForeignTask &operator=(ForeignTask &&)      = delete;
    ~ForeignTask() {
        if (handle_) {
            handle_.destroy();
        }
    }

    [[nodiscard]] auto await_ready() const noexcept -> bool { return false; }
    [[nodiscard]] auto await_suspend(std::coroutine_handle<> parent) const noexcept -> std::coroutine_handle<> {
        handle_.promise().parent = parent;
        return handle_;
    }
    void await_resume() const noexcept {}

  private:
    explicit ForeignTask(Handle handle) noexcept : handle_(handle) {}

    Handle handle_;
};

} // namespace test_support
