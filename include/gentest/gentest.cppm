module;

#include "gentest/benchmark.h"
#include "gentest/golden_file.h"
#include "gentest/runner.h"
#include "gentest/temporary_directory.h"
// Installed interfaces have adjacent headers; build-system staging may copy only module files.
#if __has_include("record.h")
#include "record.h"
#else
#include "gentest/record.h"
#endif

#ifdef EXPECT_THROW
#undef EXPECT_THROW
#endif
#ifdef EXPECT_NO_THROW
#undef EXPECT_NO_THROW
#endif
#ifdef ASSERT_THROW
#undef ASSERT_THROW
#endif
#ifdef ASSERT_NO_THROW
#undef ASSERT_NO_THROW
#endif

export module gentest;

export namespace gentest {

using ::gentest::BenchmarkExecution;
using ::gentest::BenchmarkOptions;
using ::gentest::BenchmarkTimeSource;
using ::gentest::currentMeasurement;
using ::gentest::DurationSummary;
using ::gentest::MeasurementKind;
using ::gentest::MeasurementSampling;
using ::gentest::MeasurementSnapshot;
using ::gentest::NamedTimingStatistics;
using ::gentest::PrimaryMeasurement;
using ::gentest::recordTimingSamples;
using ::gentest::setBenchmarkDuration;
using ::gentest::TimingStatistics;

using ::gentest::add_log_sink;
using ::gentest::assert_eq;
using ::gentest::assert_false;
using ::gentest::assert_true;
using ::gentest::assertion;
using ::gentest::AsyncFixtureSetup;
using ::gentest::AsyncFixtureTearDown;
using ::gentest::awaitable;
using ::gentest::Case;
using ::gentest::CurrentContext;
using ::gentest::CurrentContextLease;
using ::gentest::currentNotifier;
using ::gentest::CurrentToken;
using ::gentest::decodeNotification;
using ::gentest::diagnostic_context;
using ::gentest::DiagnosticContext;
using ::gentest::EncodedNotification;
using ::gentest::encodeNotification;
using ::gentest::expect;
using ::gentest::expect_eq;
using ::gentest::expect_false;
using ::gentest::expect_ge;
using ::gentest::expect_golden_file;
using ::gentest::expect_gt;
using ::gentest::expect_le;
using ::gentest::expect_lt;
using ::gentest::expect_ne;
using ::gentest::expect_that;
using ::gentest::expect_true;
using ::gentest::fail;
using ::gentest::failure;
using ::gentest::FixtureLifetime;
using ::gentest::FixtureSetup;
using ::gentest::FixtureTearDown;
using ::gentest::format_value;
using ::gentest::FrameworkEvent;
using ::gentest::FrameworkEventVisitor;
using ::gentest::FrameworkPhase;
using ::gentest::get_current_context;
using ::gentest::get_current_token;
using ::gentest::log;
using ::gentest::LogSink;
using ::gentest::LogSinkHandle;
using ::gentest::make_ostream_log_sink;
using ::gentest::Notification;
using ::gentest::NotificationKind;
using ::gentest::NotificationLimits;
using ::gentest::NotificationObserver;
using ::gentest::notificationProtocolVersion;
using ::gentest::notificationRecordLimit;
using ::gentest::NotificationSink;
using ::gentest::Notifier;
using ::gentest::NotifyResult;
using ::gentest::ProducerIdentity;
using ::gentest::PropertyValue;
using ::gentest::record_data;
using ::gentest::record_property;
using ::gentest::RecordOptions;
using ::gentest::RecordScope;
using ::gentest::registered_cases;
using ::gentest::remove_all_log_sinks;
using ::gentest::remove_log_sink;
using ::gentest::require;
using ::gentest::require_eq;
using ::gentest::require_false;
using ::gentest::require_ge;
using ::gentest::require_gt;
using ::gentest::require_le;
using ::gentest::require_lt;
using ::gentest::require_ne;
using ::gentest::require_that;
using ::gentest::restore_default_log_sink;
using ::gentest::run_all_tests;
using ::gentest::run_cases;
using ::gentest::RunConfiguration;
using ::gentest::set_current_context;
using ::gentest::set_current_token;
using ::gentest::skip;
using ::gentest::skip_if;
using ::gentest::SuspensionKind;
using ::gentest::TemporaryDirectory;
using ::gentest::WatchdogConfig;
using ::gentest::WatchdogFailure;
using ::gentest::WatchdogFailureCode;
using ::gentest::WatchdogModel;
using ::gentest::WatchdogResult;
using ::gentest::xfail;
using ::gentest::xfail_if;

namespace approx {
using ::gentest::approx::Approx;
using ::gentest::approx::operator==;
using ::gentest::approx::operator!=;
} // namespace approx

namespace match {
using ::gentest::match::AllOf;
using ::gentest::match::Any;
using ::gentest::match::AnyOf;
using ::gentest::match::ArgPredicate;
using ::gentest::match::ElementsAre;
using ::gentest::match::EndsWith;
using ::gentest::match::Eq;
using ::gentest::match::Ge;
using ::gentest::match::Gt;
using ::gentest::match::InRange;
using ::gentest::match::Le;
using ::gentest::match::Lt;
using ::gentest::match::MatchResult;
using ::gentest::match::Near;
using ::gentest::match::Not;
using ::gentest::match::StartsWith;
using ::gentest::match::StrContains;
} // namespace match

namespace async {
using ::gentest::async::bind_continuation;
using ::gentest::async::continuation_handle;
using ::gentest::async::event;
using ::gentest::async::future;
using ::gentest::async::make_continuation;
using ::gentest::async::manual_event;
using ::gentest::async::operation_cancelled;
using ::gentest::async::promise;
using ::gentest::async::sleep_for;
using ::gentest::async::sleep_until;
using ::gentest::async::wait_for;
using ::gentest::async::wait_result;
using ::gentest::async::wait_status;
using ::gentest::async::wait_until;
using ::gentest::async::when_all;
using ::gentest::async::when_any;
using ::gentest::async::yield;
} // namespace async

namespace asserts {
using ::gentest::asserts::ASSERT_EQ;
using ::gentest::asserts::ASSERT_FALSE;
using ::gentest::asserts::ASSERT_GE;
using ::gentest::asserts::ASSERT_GT;
using ::gentest::asserts::ASSERT_LE;
using ::gentest::asserts::ASSERT_LT;
using ::gentest::asserts::ASSERT_NE;
using ::gentest::asserts::ASSERT_NO_THROW;
using ::gentest::asserts::ASSERT_THAT;
using ::gentest::asserts::ASSERT_THROW;
using ::gentest::asserts::ASSERT_TRUE;
using ::gentest::asserts::EXPECT_EQ;
using ::gentest::asserts::EXPECT_FALSE;
using ::gentest::asserts::EXPECT_GE;
using ::gentest::asserts::EXPECT_GT;
using ::gentest::asserts::EXPECT_LE;
using ::gentest::asserts::EXPECT_LT;
using ::gentest::asserts::EXPECT_NE;
using ::gentest::asserts::EXPECT_NO_THROW;
using ::gentest::asserts::EXPECT_THAT;
using ::gentest::asserts::EXPECT_THROW;
using ::gentest::asserts::EXPECT_TRUE;
} // namespace asserts

} // namespace gentest
