#pragma once

#include <cstdint>
#include <memory>
#include <string_view>

// libstdc++ provides duration types separately from calendar and formatting support.
#if defined(__GLIBCXX__) && __has_include(<bits/chrono.h>)
#include <bits/chrono.h>
#else
#include <chrono>
#endif

namespace gentest {

class NotificationSink;

struct ProducerIdentity {
    std::uint64_t id         = 0;
    std::uint64_t generation = 0;

    friend auto operator==(const ProducerIdentity &, const ProducerIdentity &) -> bool = default;
};

enum class NotificationKind : std::uint8_t {
    subject_started   = 1,
    progress          = 2,
    custom            = 3,
    silence_allowance = 4,
    subject_finished  = 5,
};

enum class NotifyResult {
    accepted,
    disabled,
    invalid_record,
    unsupported_version,
    record_too_large,
    queue_overflow,
    transport_error,
    closed,
    resource_exhausted,
};

namespace detail {
struct NotificationForwarder;
}

class Notifier {
  public:
    Notifier() noexcept = default;
    Notifier(std::shared_ptr<NotificationSink> sink, ProducerIdentity producer, std::uint64_t subject) noexcept;

    [[nodiscard]] auto active() const noexcept -> bool { return static_cast<bool>(sink_); }
    [[nodiscard]] auto producer() const noexcept -> ProducerIdentity { return producer_; }
    [[nodiscard]] auto subject() const noexcept -> std::uint64_t { return subject_; }
    [[nodiscard]] auto forSubject(std::uint64_t subject) const noexcept -> Notifier;

    [[nodiscard]] auto start(std::string_view label = {}) const noexcept -> NotifyResult;
    [[nodiscard]] auto finish() const noexcept -> NotifyResult;
    [[nodiscard]] auto progress(std::string_view label = {}) const noexcept -> NotifyResult;
    [[nodiscard]] auto notify(std::string_view topic, std::string_view payload) const noexcept -> NotifyResult;
    [[nodiscard]] auto allowSilenceFor(std::chrono::nanoseconds duration, std::string_view reason = {}) const noexcept -> NotifyResult;

  private:
    friend struct detail::NotificationForwarder;
    [[nodiscard]] auto send(NotificationKind kind, std::string_view topic, std::string_view payload,
                            std::chrono::nanoseconds allowance = {}) const noexcept -> NotifyResult;

    std::shared_ptr<NotificationSink> sink_{};
    ProducerIdentity                  producer_{};
    std::uint64_t                     subject_ = 0;
};

} // namespace gentest
