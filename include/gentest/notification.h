#pragma once

#include "gentest/notifier.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace gentest {

inline constexpr std::uint16_t notificationProtocolVersion = 1;
inline constexpr std::size_t   notificationRecordLimit     = 4096;

struct NotificationLimits {
    std::size_t queueCapacity   = 256;
    std::size_t maximumSubjects = 256;
};

// Payload views are valid only during submit/observer calls or while the decoded
// wire buffer remains alive. Sinks must copy the data before accepting a record.
struct Notification {
    ProducerIdentity         producer{};
    std::uint64_t            subject  = 0;
    std::uint64_t            sequence = 0;
    NotificationKind         kind     = NotificationKind::custom;
    std::chrono::nanoseconds allowance{};
    std::string_view         topic{};
    std::string_view         payload{};
};

struct EncodedNotification {
    std::array<std::byte, notificationRecordLimit> bytes{};
    std::size_t                                    size = 0;

    [[nodiscard]] auto view() const noexcept -> std::span<const std::byte> { return {bytes.data(), size}; }
};

// Version 1 is little endian: version:u16, kind:u8, reserved:u8, size:u32,
// producer:u64, generation:u64, subject:u64, sequence:u64, allowance_ns:u64,
// topic_size:u16, payload_size:u16, followed by exact topic and payload bytes.
// No native structs, pointers, timestamps, or terminating NULs are transmitted.
[[nodiscard]] auto encodeNotification(const Notification &notification, EncodedNotification &encoded) noexcept -> NotifyResult;
[[nodiscard]] auto decodeNotification(std::span<const std::byte> encoded, Notification &notification) noexcept -> NotifyResult;

class NotificationSink {
  public:
    virtual ~NotificationSink() = default;

    // May be called concurrently. Admission must be bounded and nonblocking.
    // Input sequence is zero: the sink assigns a strictly increasing sequence
    // per producer incarnation when serializing accepted records for delivery.
    [[nodiscard]] virtual auto submit(const Notification &notification) noexcept -> NotifyResult = 0;

    // Validation can fail before admission. Sinks can latch that failure even
    // when an application ignores the returned status.
    virtual void onError(NotifyResult) noexcept {}

    // The runner calls this before its own records, because a burst of short
    // cases can outrun a transport that submit() must not wait for. A sink with
    // a bounded queue waits here for at most the limit until it has room to
    // spare, and returns whether it does. It returns true at once after an error,
    // which submit() then reports.
    [[nodiscard]] virtual auto awaitCapacity([[maybe_unused]] std::chrono::milliseconds limit) noexcept -> bool { return true; }
};

enum class WatchdogFailureCode {
    inactivity,
    invalid_configuration,
    capacity_exceeded,
    invalid_record,
    invalid_time,
    resource_exhausted,
    transport_error,
    producer_overload,
    observation_failure,
    process_exited,
    shutdown_timeout,
    closed,
};

struct WatchdogFailure {
    WatchdogFailureCode code = WatchdogFailureCode::inactivity;
    ProducerIdentity    producer{};
    std::uint64_t       subject  = 0;
    std::uint64_t       sequence = 0;
    std::string         label{};
    std::string         detail{};
};

class NotificationObserver {
  public:
    virtual ~NotificationObserver()                               = default;
    virtual void onNotification(const Notification &notification) = 0;
    virtual void onExpired(const WatchdogFailure &failure)        = 0;
};

struct WatchdogConfig {
    std::chrono::nanoseconds inactivityTimeout{};
    std::chrono::nanoseconds maximumSilence  = std::chrono::minutes(5);
    std::size_t              maximumSubjects = 256;
};

enum class WatchdogResult { accepted, ignored, failed };

// The model has one serialized owner and never reads a clock itself. Start arms
// a subject, progress renews only that subject, and finish disarms it. Ordinary
// custom records cannot renew a deadline. An allowance sets a temporary deadline
// to receipt time plus its bounded duration; progress restores the normal timeout.
// Deadline equality expires before any record at that instant is considered.
// A subject_started from a newer generation of a known producer ID retires every
// subject still armed for the older generation; older-generation records are ignored.
class WatchdogModel {
  public:
    using Clock     = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;

    explicit WatchdogModel(WatchdogConfig config) noexcept;
    ~WatchdogModel();
    WatchdogModel(WatchdogModel &&) noexcept;
    auto operator=(WatchdogModel &&) noexcept -> WatchdogModel &;
    WatchdogModel(const WatchdogModel &)                     = delete;
    auto operator=(const WatchdogModel &) -> WatchdogModel & = delete;

    [[nodiscard]] auto accept(const Notification &notification, TimePoint now) noexcept -> WatchdogResult;
    [[nodiscard]] auto advance(TimePoint now) noexcept -> WatchdogResult;
    [[nodiscard]] auto fail(WatchdogFailure failure) noexcept -> WatchdogResult;
    [[nodiscard]] auto nextDeadline() const noexcept -> std::optional<TimePoint>;
    [[nodiscard]] auto failure() const noexcept -> const std::optional<WatchdogFailure> &;
    [[nodiscard]] auto activeSubjects() const noexcept -> std::size_t;

  private:
    struct Impl;
    std::unique_ptr<Impl>          impl_;
    std::optional<WatchdogFailure> setupFailure_;
};

} // namespace gentest
