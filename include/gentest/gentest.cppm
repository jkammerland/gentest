module;

#include "gentest/benchmark.h"
#include "gentest/runner.h"
#include "gentest/temporary_directory.h"
// Installed interfaces have adjacent headers; build-system staging may copy only module files.
#if __has_include("record.h")
#include "record.h"
#else
#include "gentest/record.h"
#endif

export module gentest;

#include "gentest/detail/assertion_exports.h"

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
using ::gentest::AsyncFixtureSetup;
using ::gentest::AsyncFixtureTearDown;
using ::gentest::awaitable;
using ::gentest::capture_output;
using ::gentest::CapturedOutput;
using ::gentest::Case;
using ::gentest::ContextGuard;
using ::gentest::current_context;
using ::gentest::CurrentContext;
using ::gentest::CurrentContextLease;
using ::gentest::currentNotifier;
using ::gentest::CurrentToken;
using ::gentest::decodeNotification;
using ::gentest::diagnostic_context;
using ::gentest::DiagnosticContext;
using ::gentest::EncodedNotification;
using ::gentest::encodeNotification;
using ::gentest::FixtureLifetime;
using ::gentest::FixtureSetup;
using ::gentest::FixtureTearDown;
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
using ::gentest::TestContext;
using ::gentest::use_context;
using ::gentest::WatchdogConfig;
using ::gentest::WatchdogFailure;
using ::gentest::WatchdogFailureCode;
using ::gentest::WatchdogModel;
using ::gentest::WatchdogResult;
using ::gentest::xfail;
using ::gentest::xfail_if;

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

} // namespace gentest
