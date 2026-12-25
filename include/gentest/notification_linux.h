#pragma once

#include <chrono>
#include <cstddef>
#include <gentest/notification.h>
#include <memory>
#include <optional>

namespace gentest {

// Both descriptors are owned by their holder. Passing them to attach or a monitor
// consumes them, including when construction fails. The socket must be an
// AF_UNIX SOCK_SEQPACKET socket and the fault descriptor an eventfd; both are
// checked before either is configured or written.
struct NotificationDescriptors {
    int socket{-1};
    int fault{-1};
};

class LinuxNotificationChannel {
  public:
    static LinuxNotificationChannel create();
    ~LinuxNotificationChannel();
    LinuxNotificationChannel(LinuxNotificationChannel &&other) noexcept;
    LinuxNotificationChannel &operator=(LinuxNotificationChannel &&other) noexcept;
    LinuxNotificationChannel(const LinuxNotificationChannel &)            = delete;
    LinuxNotificationChannel &operator=(const LinuxNotificationChannel &) = delete;

    [[nodiscard]] NotificationDescriptors producer() const noexcept;
    [[nodiscard]] NotificationDescriptors monitor() const noexcept;
    [[nodiscard]] NotificationDescriptors releaseProducer() noexcept;
    [[nodiscard]] NotificationDescriptors releaseMonitor() noexcept;

  private:
    struct Endpoints {
        NotificationDescriptors producer;
        NotificationDescriptors monitor;
    };
    explicit LinuxNotificationChannel(Endpoints endpoints) noexcept;
    NotificationDescriptors producer_;
    NotificationDescriptors monitor_;
};

// A dedicated writer preserves the order of locally admitted records. Accepted
// means queued locally, not acknowledged by the parent. After fork, attach a new
// sink to fresh descriptors; inherited live sinks reject use.
// Repeating a subject's latest progress label uses no extra slot while it is
// queued. A label change, lifecycle event or silence allowance starts a new record.
// Once the monitor has failed, status() is transport_error. A monitor that has
// finished can go away first; only a later record then fails.
class LinuxNotificationSink final : public NotificationSink {
  public:
    static std::shared_ptr<LinuxNotificationSink> attach(NotificationDescriptors descriptors, ProducerIdentity producer,
                                                         std::size_t queueCapacity = 256);
    ~LinuxNotificationSink() override;

    NotifyResult               submit(const Notification &notification) noexcept override;
    void                       onError(NotifyResult result) noexcept override;
    [[nodiscard]] bool         awaitCapacity(std::chrono::milliseconds limit) noexcept override;
    [[nodiscard]] NotifyResult status() const noexcept;

    // Bounded drain: on timeout, signal a terminal transport fault and discard
    // pending records. The peer must keep receiving while drain is in progress.
    [[nodiscard]] bool close(std::chrono::milliseconds timeout = std::chrono::seconds(1)) noexcept;

  private:
    struct State;
    explicit LinuxNotificationSink(std::shared_ptr<State> state);
    std::shared_ptr<State> state_;
};

// Missing environment disables notification; malformed configuration throws. The
// first successful call adopts the inherited descriptors and sets FD_CLOEXEC.
// Descriptor numbers from the environment are not trusted: unless they name a
// SOCK_SEQPACKET socket and an eventfd the call throws and leaves both numbers
// open and unmodified, because they may belong to unrelated files by then.
[[nodiscard]] Notifier notifierFromEnvironment(std::uint64_t subject = 1);

struct WatchdogMonitorOptions {
    std::size_t               observerCapacity{256};
    std::chrono::milliseconds shutdownGrace{1000};
    std::chrono::milliseconds shutdownCutoff{2000};
};

struct WatchdogMonitorOutcome {
    std::optional<WatchdogFailure> failure;
    bool                           processExited{false};
    bool                           stopRequested{false};
    bool                           killSent{false};
    bool                           complete{false};
};

// No application callback executes on the enforcement thread. Observer callbacks
// are serialized on a separate bounded dispatcher and must return promptly. When
// its queue is full, enforcement waits up to 250 ms before observation fails.
class WatchdogMonitor {
  public:
    WatchdogMonitor(NotificationDescriptors descriptors, ProducerIdentity producer, WatchdogConfig config,
                    std::shared_ptr<NotificationObserver> observer = {}, WatchdogMonitorOptions options = {});
    // Destroying a started monitor calls close(). Without a preceding finish()
    // that requests stop: the installed process owner is asked to stop (stop
    // eventfd or SIGTERM) and is sent SIGKILL through the registered pidfds if
    // it is still alive after shutdownGrace. Call finish() first when the
    // supervised process must survive the monitor.
    ~WatchdogMonitor();
    WatchdogMonitor(const WatchdogMonitor &)            = delete;
    WatchdogMonitor &operator=(const WatchdogMonitor &) = delete;

    // pidfds and optional eventfd are duplicated. The caller retains process
    // ownership and must reap it. An eventfd requests cooperative owner cleanup;
    // without one the monitor sends SIGTERM through the process pidfd.
    void setProcessOwner(int pidfd, int stopEventFd = -1);
    void addEscalationPidfd(int pidfd);
    void start();
    // Allow subjects to remain open during owner-directed shutdown.
    void disarm() noexcept;
    // Drain pending records. After reaping an armed process, close() joins the
    // monitor so outcome() includes the verdict on its final subject state.
    void                                 finish() noexcept;
    void                                 requestStop() noexcept;
    void                                 fail(WatchdogFailure failure) noexcept;
    [[nodiscard]] WatchdogMonitorOutcome outcome() const;
    [[nodiscard]] bool                   waitFor(std::chrono::milliseconds timeout) const;

    // Finish enforcement before draining callbacks. Callback drain can wait for
    // a user callback to return; it cannot delay process termination. The owner
    // must serialize start(), close(), and destruction. Do not call close()
    // from an observer callback; control requests and queries remain concurrent.
    // Unless finish() was requested or supervision already completed, close()
    // requests stop and therefore signals the supervised process as on failure.
    void close();

  private:
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace gentest
