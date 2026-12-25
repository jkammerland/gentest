#pragma once

#include <gentest/notification.h>

namespace gentest {

#ifdef _WIN32
using NativeNotificationHandle = void *; // HANDLE
using NativeProcessHandle      = void *; // HANDLE to the process
#else
using NativeNotificationHandle = int; // local stream socket
using NativeProcessHandle      = int; // pid of an unreaped direct child
#endif

// The launcher passes just the producer endpoint across exec/CreateProcess.
// Adopt the inherited handle once in the child and close the parent's copy.
class NativeNotificationEndpoint {
  public:
    NativeNotificationEndpoint() noexcept = default;
    explicit NativeNotificationEndpoint(NativeNotificationHandle inherited);
    ~NativeNotificationEndpoint();
    NativeNotificationEndpoint(NativeNotificationEndpoint &&other) noexcept;
    NativeNotificationEndpoint &operator=(NativeNotificationEndpoint &&other) noexcept;
    NativeNotificationEndpoint(const NativeNotificationEndpoint &)            = delete;
    NativeNotificationEndpoint &operator=(const NativeNotificationEndpoint &) = delete;

    [[nodiscard]] NativeNotificationHandle get() const noexcept { return handle_; }

  private:
#ifdef _WIN32
    NativeNotificationHandle handle_{};
#else
    NativeNotificationHandle handle_{-1};
#endif
};

struct NativeNotificationChannel {
    NativeNotificationEndpoint       producer;
    NativeNotificationEndpoint       monitor;
    static NativeNotificationChannel create();
};

class NativeNotificationSink final : public NotificationSink {
  public:
    static std::shared_ptr<NativeNotificationSink> attach(NativeNotificationEndpoint endpoint, ProducerIdentity producer,
                                                          std::size_t queueCapacity = 256);
    ~NativeNotificationSink() override;
    NotifyResult               submit(const Notification &notification) noexcept override;
    void                       onError(NotifyResult result) noexcept override;
    [[nodiscard]] bool         awaitCapacity(std::chrono::milliseconds limit) noexcept override;
    [[nodiscard]] NotifyResult status() const noexcept;

    // A cooperative producer can check for stop during work. It is also true
    // after a failure, when no request can arrive. Call close once, after
    // finishing all subjects and cleaning up, to acknowledge shutdown.
    [[nodiscard]] bool stopRequested() const noexcept;
    [[nodiscard]] bool close(std::chrono::milliseconds timeout = std::chrono::seconds(1)) noexcept;

  private:
    struct State;
    explicit NativeNotificationSink(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

struct NativeWatchdogOptions {
    std::chrono::milliseconds startupTimeout{5000};
    std::chrono::milliseconds workTimeout{60000};
    std::chrono::milliseconds cleanupTimeout{2000};
    std::chrono::milliseconds shutdownGrace{250};
    std::chrono::milliseconds shutdownCutoff{2000};
    std::size_t               observerCapacity{256};
};

struct NativeWatchdogOutcome {
    std::optional<WatchdogFailure> failure;
    // Subject state freezes at the first failure. The later shutdown
    // acknowledgment, EOF and process exit are observed independently.
    bool subjectsFinished{};
    bool cleanupAcknowledged{};
    bool transportClosed{};
    bool processExited{};
    bool stopRequested{};
    bool killSent{};
    bool shutdownTimedOut{};
};

// Enforce on the calling thread until exit or the shutdown cutoff. Callbacks
// drain on another thread and must return before this function returns. When
// their queue is full, enforcement waits up to 250 ms before observation fails.
// The launcher retains ownership. On POSIX it must keep the child waitable, with
// no other waiter, until this function returns. On Windows pass a real process
// handle with query, synchronize and terminate rights. Always check exit status.
[[nodiscard]] NativeWatchdogOutcome monitorNativeProcess(NativeNotificationEndpoint endpoint, NativeProcessHandle process,
                                                         ProducerIdentity producer, WatchdogConfig config,
                                                         NativeWatchdogOptions                 options  = {},
                                                         std::shared_ptr<NotificationObserver> observer = {});

} // namespace gentest
