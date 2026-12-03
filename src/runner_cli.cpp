#include "runner_cli.h"

#include "runner_debug.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fmt/format.h>
#include <limits>
#include <random>
#include <string>
#include <string_view>
#include <utility>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace gentest::runner {
namespace {

auto env_value(const char *name) -> std::string {
#if defined(_WIN32) && defined(_MSC_VER)
    char  *value  = nullptr;
    size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || value == nullptr)
        return {};
    std::string result(value);
    std::free(value);
    return result;
#else
    const char *value = std::getenv(name);
    return value == nullptr ? std::string{} : std::string(value);
#endif
}

bool env_has_value(const char *name) { return !env_value(name).empty(); }

bool env_equals(const char *name, std::string_view expected) { return env_value(name) == expected; }

bool env_flag_enabled(const char *name) {
    const auto value = env_value(name);
    return value == "1" || value == "true" || value == "TRUE" || value == "yes" || value == "YES" || value == "on" || value == "ON";
}

bool env_flag_disabled(const char *name) {
    const auto value = env_value(name);
    return value == "0" || value == "false" || value == "FALSE" || value == "no" || value == "NO" || value == "off" || value == "OFF";
}

bool stdout_is_tty() {
#if defined(_WIN32)
    return _isatty(_fileno(stdout)) != 0;
#else
    return ::isatty(::fileno(stdout)) != 0;
#endif
}

bool env_no_color() { return env_has_value("NO_COLOR") || env_has_value("GENTEST_NO_COLOR"); }
bool env_github_actions() { return env_has_value("GITHUB_ACTIONS"); }
bool env_plain_output() {
    return !stdout_is_tty() || env_equals("TERM", "dumb") || env_has_value("CI") || env_has_value("CODEX_CI") ||
           env_flag_enabled("GENTEST_NO_ASYNC_LIVE") || env_flag_disabled("GENTEST_ASYNC_LIVE");
}

enum class ParseU64DecimalStatus {
    Ok,
    Empty,
    NonDecimal,
    Overflow,
};

struct ParseU64DecimalResult {
    std::uint64_t         value  = 0;
    ParseU64DecimalStatus status = ParseU64DecimalStatus::Ok;
};

static ParseU64DecimalResult parse_u64_decimal_strict(std::string_view s) {
    if (s.empty())
        return ParseU64DecimalResult{.value = 0, .status = ParseU64DecimalStatus::Empty};

    std::uint64_t v = 0;
    for (const char ch : s) {
        if (ch < '0' || ch > '9')
            return ParseU64DecimalResult{.value = 0, .status = ParseU64DecimalStatus::NonDecimal};

        const auto digit = static_cast<std::uint64_t>(ch - '0');
        const auto maxv  = static_cast<std::uint64_t>(-1);
        if (v > (maxv - digit) / 10)
            return ParseU64DecimalResult{.value = 0, .status = ParseU64DecimalStatus::Overflow};
        v = v * 10 + digit;
    }

    return ParseU64DecimalResult{.value = v, .status = ParseU64DecimalStatus::Ok};
}

// Largest in-process repeat count; larger requests are rejected, not clamped.
constexpr std::uint64_t kMaxRepeat = 1000000;

// The histogram is allocated only after the measurement, so an absurd bin count must
// fail here instead of running everything first and then dying in the allocation.
constexpr std::uint64_t kMaxJitterBins = 10000;

static std::uint64_t make_random_seed() {
    std::random_device rd;
    const auto         hi = static_cast<std::uint64_t>(rd()) << 32U;
    const auto         lo = static_cast<std::uint64_t>(rd());
    return hi ^ lo;
}

} // namespace

bool parse_cli(std::span<const char *> args, CliOptions &out_opt) {
    if (args.size() > 1 && args[1] && std::string_view(args[1]) == "--approve-golden") {
        const auto is_path = [](const char *argument) { return argument && *argument && !std::string_view(argument).starts_with("--"); };
        if (args.size() != 4 || !is_path(args[2]) || !is_path(args[3])) {
            fmt::print(stderr, "error: use --approve-golden <actual-file> <baseline-file> on its own\n");
            return false;
        }
        if (env_has_value("CI") || env_github_actions() || env_has_value("CODEX_CI")) {
            fmt::print(stderr, "error: golden file approval is disabled in CI\n");
            return false;
        }

        out_opt                 = {};
        out_opt.mode            = Mode::ApproveGolden;
        out_opt.golden_actual   = args[2];
        out_opt.golden_baseline = args[3];
        return true;
    }

    CliOptions        opt{};
    std::vector<bool> omit_replay_argument(args.size(), false);

    bool wants_help              = false;
    bool wants_list_tests        = false;
    bool wants_list_selected     = false;
    bool wants_list_meta         = false;
    bool wants_list_json         = false;
    bool wants_list_death        = false;
    bool wants_list_benches      = false;
    bool wants_list_tags         = false;
    bool no_color_flag           = false;
    bool github_annotations_flag = false;

    bool seen_repeat               = false;
    bool seen_kind                 = false;
    bool seen_async_log_tail       = false;
    bool seen_bench_min_epoch_time = false;
    bool seen_bench_min_total_time = false;
    bool seen_bench_max_total_time = false;
    bool seen_bench_warmup         = false;
    bool seen_bench_epochs         = false;
    bool seen_jitter_bins          = false;
    bool seen_time_unit            = false;
    bool seen_report_format        = false;
    bool seen_output               = false;
    bool seen_log_output           = false;

    enum class ValueMatch { No, Yes, Error };
    auto match_value = [&](std::size_t &i, std::string_view s, std::string_view opt_name, std::string_view &value) -> ValueMatch {
        if (s == opt_name) {
            if (i + 1 >= args.size() || !args[i + 1]) {
                fmt::print(stderr, "error: {} requires a value\n", opt_name);
                return ValueMatch::Error;
            }
            value = std::string_view(args[i + 1]);
            if (value.empty()) {
                fmt::print(stderr, "error: {} requires a non-empty value\n", opt_name);
                return ValueMatch::Error;
            }
            ++i;
            return ValueMatch::Yes;
        }
        if (s.size() > opt_name.size() && s.starts_with(opt_name) && s[opt_name.size()] == '=') {
            value = s.substr(opt_name.size() + 1);
            if (value.empty()) {
                fmt::print(stderr, "error: {} requires a non-empty value\n", opt_name);
                return ValueMatch::Error;
            }
            return ValueMatch::Yes;
        }
        return ValueMatch::No;
    };
    enum class OptionParseResult { NoMatch, Consumed, Error };
    auto parse_value_option = [&](std::size_t &i, std::string_view s, std::string_view opt_name, auto &&on_value) -> OptionParseResult {
        const auto       option_index = i;
        std::string_view value;
        switch (match_value(i, s, opt_name, value)) {
        case ValueMatch::Error: return OptionParseResult::Error;
        case ValueMatch::Yes:
            if (!on_value(value))
                return OptionParseResult::Error;
            if (opt_name == "--seed" || opt_name == "--repeat") {
                for (auto consumed = option_index; consumed <= i; ++consumed) {
                    omit_replay_argument[consumed] = true;
                }
            }
            return OptionParseResult::Consumed;
        case ValueMatch::No: return OptionParseResult::NoMatch;
        }
        return OptionParseResult::NoMatch;
    };

    auto parse_u64_option = [&](std::string_view opt_name, std::string_view value, std::uint64_t &out) -> bool {
        const ParseU64DecimalResult parsed = parse_u64_decimal_strict(value);
        if (parsed.status != ParseU64DecimalStatus::Ok) {
            if (parsed.status == ParseU64DecimalStatus::Empty) {
                fmt::print(stderr, "error: {} requires a value\n", opt_name);
            } else if (parsed.status == ParseU64DecimalStatus::Overflow) {
                fmt::print(stderr, "error: {} value is out of range for uint64: '{}'\n", opt_name, value);
            } else {
                fmt::print(stderr, "error: {} must be a non-negative decimal integer, got: '{}'\n", opt_name, value);
            }
            return false;
        }
        out = parsed.value;
        return true;
    };

    auto parse_double_option = [&](std::string_view opt_name, std::string_view value, double &out) -> bool {
        if (value.empty()) {
            fmt::print(stderr, "error: {} requires a value\n", opt_name);
            return false;
        }
        std::size_t idx = 0;
        try {
            out = std::stod(std::string(value), &idx);
        } catch (...) {
            fmt::print(stderr, "error: {} must be a floating-point value, got: '{}'\n", opt_name, value);
            return false;
        }
        if (idx != value.size() || !std::isfinite(out)) {
            fmt::print(stderr, "error: {} must be a finite floating-point value, got: '{}'\n", opt_name, value);
            return false;
        }
        return true;
    };

    auto parse_kind_option = [&](std::string_view value, KindFilter &out_kind) -> bool {
        if (value == "all") {
            out_kind = KindFilter::All;
            return true;
        }
        if (value == "test" || value == "tests") {
            out_kind = KindFilter::Test;
            return true;
        }
        if (value == "bench" || value == "benches" || value == "benchmark" || value == "benchmarks") {
            out_kind = KindFilter::Bench;
            return true;
        }
        if (value == "jitter" || value == "jitters") {
            out_kind = KindFilter::Jitter;
            return true;
        }
        fmt::print(stderr, "error: --kind must be one of all,test,bench,jitter; got: '{}'\n", value);
        return false;
    };

    auto parse_time_unit_option = [&](std::string_view value, TimeUnitMode &out_mode) -> bool {
        if (value == "auto") {
            out_mode = TimeUnitMode::Auto;
            return true;
        }
        if (value == "ns") {
            out_mode = TimeUnitMode::Ns;
            return true;
        }
        fmt::print(stderr, "error: --time-unit must be one of auto,ns; got: '{}'\n", value);
        return false;
    };

    auto parse_report_format_option = [&](std::string_view value, MeasuredReportFormat &out_format) -> bool {
        if (value == "table") {
            out_format = MeasuredReportFormat::Table;
            return true;
        }
        if (value == "markdown" || value == "md") {
            out_format = MeasuredReportFormat::Markdown;
            return true;
        }
        if (value == "csv") {
            out_format = MeasuredReportFormat::Csv;
            return true;
        }
        if (value == "json") {
            out_format = MeasuredReportFormat::Json;
            return true;
        }
        fmt::print(stderr, "error: --report-format must be one of table,markdown,csv,json; got: '{}'\n", value);
        return false;
    };

    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
    auto set_unique_string_option = [&](const char *&out_value, std::string_view opt_name, std::string_view value) -> bool {
        if (out_value) {
            fmt::print(stderr, "error: duplicate {}\n", opt_name);
            return false;
        }
        out_value = value.data();
        return true;
    };

    // Single-valued options reject repetition instead of silently choosing a winner.
    auto reject_duplicate_option = [&](bool &seen, std::string_view opt_name) -> bool {
        if (seen) {
            fmt::print(stderr, "error: duplicate {}\n", opt_name);
            return false;
        }
        seen = true;
        return true;
    };

    auto parse_non_negative_double_option = [&](std::string_view opt_name, std::string_view value, double &out) -> bool {
        if (!parse_double_option(opt_name, value, out))
            return false;
        if (out < 0.0) {
            fmt::print(stderr, "error: {} must be non-negative\n", opt_name);
            return false;
        }
        return true;
    };

    std::size_t start = 0;
    if (!args.empty() && args[0] && args[0][0] != '-') {
        start          = 1; // Skip argv[0] (program name) when present.
        opt.executable = args[0];
    }
    for (std::size_t i = start; i < args.size(); ++i) {
        const char *arg = args[i];
        if (!arg)
            continue;
        const std::string_view s(arg);

        if (s == "--help") {
            wants_help = true;
            continue;
        }
        if (s == "--list-tests") {
            wants_list_tests = true;
            continue;
        }
        if (s == "--list-selected") {
            wants_list_selected = true;
            continue;
        }
        if (s == "--list") {
            wants_list_meta = true;
            continue;
        }
        if (s == "--list-json") {
            wants_list_json = true;
            continue;
        }
        if (s == "--list-death") {
            wants_list_death = true;
            continue;
        }
        if (s == "--list-tags") {
            wants_list_tags = true;
            continue;
        }
        if (s == "--list-benches") {
            wants_list_benches = true;
            continue;
        }
        if (s == "--no-color") {
            no_color_flag = true;
            continue;
        }
        if (s == "--github-annotations") {
            github_annotations_flag = true;
            continue;
        }
        if (s == "--fail-fast") {
            opt.fail_fast = true;
            continue;
        }
        if (s == "--break-on-failure") {
            if (!gentest::detail::assertion_break_supported()) {
                fmt::print(stderr, "error: --break-on-failure is unsupported on this platform\n");
                return false;
            }
            opt.break_on_failure = true;
            continue;
        }
        if (s == "--fail-on-empty") {
            opt.fail_on_empty = true;
            continue;
        }
        if (s == "--shuffle") {
            opt.shuffle = true;
            continue;
        }
        if (s == "--include-death") {
            opt.include_death = true;
            continue;
        }
        if (s == "--bench-table") {
            opt.bench_table = true;
            continue;
        }

        if (const auto result = parse_value_option(
                i, s, "--output",
                [&](std::string_view value) {
                    if (seen_output) {
                        fmt::print(stderr, "error: duplicate --output\n");
                        return false;
                    }
                    seen_output = true;
                    if (value == "full") {
                        opt.output_mode = OutputMode::Full;
                    } else if (value == "compact") {
                        opt.output_mode = OutputMode::Compact;
                    } else if (value == "failures-only") {
                        opt.output_mode = OutputMode::FailuresOnly;
                    } else {
                        fmt::print(stderr, "error: --output must be one of full,compact,failures-only; got: '{}'\n", value);
                        return false;
                    }
                    return true;
                });
            result != OptionParseResult::NoMatch) {
            if (result == OptionParseResult::Error)
                return false;
            continue;
        }
        if (const auto result =
                parse_value_option(i, s, "--log-output",
                                   [&](std::string_view value) {
                                       if (seen_log_output) {
                                           fmt::print(stderr, "error: duplicate --log-output\n");
                                           return false;
                                       }
                                       seen_log_output = true;
                                       if (value != "all" && value != "failures") {
                                           fmt::print(stderr, "error: --log-output must be one of all,failures; got: '{}'\n", value);
                                           return false;
                                       }
                                       opt.failure_logs = value == "failures";
                                       return true;
                                   });
            result != OptionParseResult::NoMatch) {
            if (result == OptionParseResult::Error)
                return false;
            continue;
        }

        if (const auto result =
                parse_value_option(i, s, "--skip-return-code",
                                   [&](std::string_view value) {
                                       std::uint64_t code = 0;
                                       if (!parse_u64_option("--skip-return-code", value, code))
                                           return false;
                                       if (opt.skip_return_code != 0 || code < 4 || code > 255) {
                                           fmt::print(stderr, "error: --skip-return-code requires one exit code between 4 and 255\n");
                                           return false;
                                       }
                                       opt.skip_return_code = static_cast<int>(code);
                                       return true;
                                   });
            result != OptionParseResult::NoMatch) {
            if (result == OptionParseResult::Error)
                return false;
            continue;
        }
        if (const auto result = parse_value_option(
                i, s, "--gentest-death-marker",
                [&](std::string_view value) { return set_unique_string_option(opt.death_test_marker, "--gentest-death-marker", value); });
            result != OptionParseResult::NoMatch) {
            if (result == OptionParseResult::Error)
                return false;
            continue;
        }

        if (s == "--gentest-death-wide") {
            opt.death_wide = true;
            continue;
        }
        if (s == "--gentest-death-watchdog") {
            opt.death_watchdog = true;
            continue;
        }

        if (const OptionParseResult seed_result = parse_value_option(i, s, "--seed",
                                                                     [&](std::string_view value) {
                                                                         if (!reject_duplicate_option(opt.seed_provided, "--seed"))
                                                                             return false;
                                                                         return parse_u64_option("--seed", value, opt.seed_value);
                                                                     });
            seed_result != OptionParseResult::NoMatch) {
            if (seed_result == OptionParseResult::Error)
                return false;
            continue;
        }

        if (const OptionParseResult repeat_result =
                parse_value_option(i, s, "--repeat",
                                   [&](std::string_view value) {
                                       if (!reject_duplicate_option(seen_repeat, "--repeat"))
                                           return false;
                                       std::uint64_t rep = 0;
                                       if (!parse_u64_option("--repeat", value, rep))
                                           return false;
                                       if (rep == 0 || rep > kMaxRepeat) {
                                           fmt::print(stderr, "error: --repeat must be between 1 and {}, got: '{}'\n", kMaxRepeat, value);
                                           return false;
                                       }
                                       opt.repeat_n = static_cast<std::size_t>(rep);
                                       return true;
                                   });
            repeat_result != OptionParseResult::NoMatch) {
            if (repeat_result == OptionParseResult::Error)
                return false;
            continue;
        }
        if (const OptionParseResult async_log_tail_result =
                parse_value_option(i, s, "--async-log-tail",
                                   [&](std::string_view value) {
                                       if (seen_async_log_tail) {
                                           fmt::print(stderr, "error: duplicate --async-log-tail\n");
                                           return false;
                                       }
                                       std::uint64_t tail = 0;
                                       if (!parse_u64_option("--async-log-tail", value, tail))
                                           return false;
                                       if (tail > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
                                           fmt::print(stderr, "error: --async-log-tail is out of range\n");
                                           return false;
                                       }
                                       opt.async_log_tail  = static_cast<std::size_t>(tail);
                                       seen_async_log_tail = true;
                                       return true;
                                   });
            async_log_tail_result != OptionParseResult::NoMatch) {
            if (async_log_tail_result == OptionParseResult::Error)
                return false;
            continue;
        }

        // Discovery owns the full case name. Both spellings share one selection slot.
        if (const auto result = parse_value_option(i, s, "--gentest-run-exact",
                                                   [&](std::string_view value) {
                                                       opt.exact_run = true;
                                                       return set_unique_string_option(opt.run_name, "--gentest-run-exact", value);
                                                   });
            result != OptionParseResult::NoMatch) {
            if (result == OptionParseResult::Error)
                return false;
            continue;
        }
        if (const OptionParseResult run_result = parse_value_option(
                i, s, "--run", [&](std::string_view value) { return set_unique_string_option(opt.run_name, "--run", value); });
            run_result != OptionParseResult::NoMatch) {
            if (run_result == OptionParseResult::Error)
                return false;
            continue;
        }
        if (const OptionParseResult filter_result = parse_value_option(
                i, s, "--filter", [&](std::string_view value) { return set_unique_string_option(opt.filter_pat, "--filter", value); });
            filter_result != OptionParseResult::NoMatch) {
            if (filter_result == OptionParseResult::Error)
                return false;
            continue;
        }
        // Repeatable selectors accumulate across both --option=value and --option value.
        bool selector_consumed = false;
        for (const auto &[name, values] : {std::pair{"--tag", &opt.include_tags}, std::pair{"--exclude-tag", &opt.exclude_tags},
                                           std::pair{"--exclude", &opt.exclude_patterns}}) {
            const auto parsed = parse_value_option(i, s, name, [&](std::string_view value) {
                values->push_back(value);
                return true;
            });
            if (parsed == OptionParseResult::Error)
                return false;
            if (parsed == OptionParseResult::Consumed) {
                selector_consumed = true;
                break;
            }
        }
        if (selector_consumed)
            continue;

        if (const OptionParseResult kind_result = parse_value_option(
                i, s, "--kind",
                [&](std::string_view value) { return reject_duplicate_option(seen_kind, "--kind") && parse_kind_option(value, opt.kind); });
            kind_result != OptionParseResult::NoMatch) {
            if (kind_result == OptionParseResult::Error)
                return false;
            continue;
        }
        if (const OptionParseResult time_unit_result = parse_value_option(i, s, "--time-unit",
                                                                          [&](std::string_view value) {
                                                                              if (seen_time_unit) {
                                                                                  fmt::print(stderr, "error: duplicate --time-unit\n");
                                                                                  return false;
                                                                              }
                                                                              if (!parse_time_unit_option(value, opt.time_unit_mode))
                                                                                  return false;
                                                                              seen_time_unit = true;
                                                                              return true;
                                                                          });
            time_unit_result != OptionParseResult::NoMatch) {
            if (time_unit_result == OptionParseResult::Error)
                return false;
            continue;
        }
        if (const OptionParseResult report_format_result =
                parse_value_option(i, s, "--report-format",
                                   [&](std::string_view value) {
                                       if (seen_report_format) {
                                           fmt::print(stderr, "error: duplicate --report-format\n");
                                           return false;
                                       }
                                       if (!parse_report_format_option(value, opt.measured_report_format))
                                           return false;
                                       seen_report_format = true;
                                       return true;
                                   });
            report_format_result != OptionParseResult::NoMatch) {
            if (report_format_result == OptionParseResult::Error)
                return false;
            continue;
        }
        if (const OptionParseResult records_result = parse_value_option(
                i, s, "--records", [&](std::string_view value) { return set_unique_string_option(opt.records_dir, "--records", value); });
            records_result != OptionParseResult::NoMatch) {
            if (records_result == OptionParseResult::Error)
                return false;
            continue;
        }
        if (const OptionParseResult junit_result = parse_value_option(
                i, s, "--junit", [&](std::string_view value) { return set_unique_string_option(opt.junit_path, "--junit", value); });
            junit_result != OptionParseResult::NoMatch) {
            if (junit_result == OptionParseResult::Error)
                return false;
            continue;
        }
        if (const OptionParseResult allure_result =
                parse_value_option(i, s, "--allure-dir",
                                   [&](std::string_view value) { return set_unique_string_option(opt.allure_dir, "--allure-dir", value); });
            allure_result != OptionParseResult::NoMatch) {
            if (allure_result == OptionParseResult::Error)
                return false;
            continue;
        }

        if (const OptionParseResult removed_run_test = parse_value_option(i, s, "--run-test",
                                                                          [&](std::string_view) {
                                                                              fmt::print(stderr,
                                                                                         "error: --run-test was removed; use --run\n");
                                                                              return false;
                                                                          });
            removed_run_test != OptionParseResult::NoMatch) {
            return false;
        }
        if (const OptionParseResult removed_run_bench =
                parse_value_option(i, s, "--run-bench",
                                   [&](std::string_view) {
                                       fmt::print(stderr, "error: --run-bench was removed; use --run with --kind=bench\n");
                                       return false;
                                   });
            removed_run_bench != OptionParseResult::NoMatch) {
            return false;
        }
        if (const OptionParseResult removed_bench_filter =
                parse_value_option(i, s, "--bench-filter",
                                   [&](std::string_view) {
                                       fmt::print(stderr, "error: --bench-filter was removed; use --filter with --kind=bench\n");
                                       return false;
                                   });
            removed_bench_filter != OptionParseResult::NoMatch) {
            return false;
        }

        if (const OptionParseResult min_epoch_result = parse_value_option(
                i, s, "--bench-min-epoch-time-s",
                [&](std::string_view value) {
                    return reject_duplicate_option(seen_bench_min_epoch_time, "--bench-min-epoch-time-s") &&
                           parse_non_negative_double_option("--bench-min-epoch-time-s", value, opt.bench_cfg.min_epoch_time_s);
                });
            min_epoch_result != OptionParseResult::NoMatch) {
            if (min_epoch_result == OptionParseResult::Error)
                return false;
            continue;
        }
        if (const OptionParseResult min_total_result = parse_value_option(
                i, s, "--bench-min-total-time-s",
                [&](std::string_view value) {
                    return reject_duplicate_option(seen_bench_min_total_time, "--bench-min-total-time-s") &&
                           parse_non_negative_double_option("--bench-min-total-time-s", value, opt.bench_cfg.min_total_time_s);
                });
            min_total_result != OptionParseResult::NoMatch) {
            if (min_total_result == OptionParseResult::Error)
                return false;
            continue;
        }
        if (const OptionParseResult max_total_result = parse_value_option(
                i, s, "--bench-max-total-time-s",
                [&](std::string_view value) {
                    return reject_duplicate_option(seen_bench_max_total_time, "--bench-max-total-time-s") &&
                           parse_non_negative_double_option("--bench-max-total-time-s", value, opt.bench_cfg.max_total_time_s);
                });
            max_total_result != OptionParseResult::NoMatch) {
            if (max_total_result == OptionParseResult::Error)
                return false;
            continue;
        }
        if (const OptionParseResult warmup_result =
                parse_value_option(i, s, "--bench-warmup",
                                   [&](std::string_view value) {
                                       if (!reject_duplicate_option(seen_bench_warmup, "--bench-warmup"))
                                           return false;
                                       std::uint64_t warmup = 0;
                                       if (!parse_u64_option("--bench-warmup", value, warmup))
                                           return false;
                                       if (warmup > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
                                           fmt::print(stderr, "error: --bench-warmup is out of range\n");
                                           return false;
                                       }
                                       opt.bench_cfg.warmup_epochs = static_cast<std::size_t>(warmup);
                                       return true;
                                   });
            warmup_result != OptionParseResult::NoMatch) {
            if (warmup_result == OptionParseResult::Error)
                return false;
            continue;
        }
        if (const OptionParseResult epochs_result =
                parse_value_option(i, s, "--bench-epochs",
                                   [&](std::string_view value) {
                                       if (!reject_duplicate_option(seen_bench_epochs, "--bench-epochs"))
                                           return false;
                                       std::uint64_t epochs = 0;
                                       if (!parse_u64_option("--bench-epochs", value, epochs))
                                           return false;
                                       if (epochs == 0) {
                                           fmt::print(stderr, "error: --bench-epochs must be at least 1\n");
                                           return false;
                                       }
                                       if (epochs > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
                                           fmt::print(stderr, "error: --bench-epochs is out of range\n");
                                           return false;
                                       }
                                       opt.bench_cfg.measure_epochs = static_cast<std::size_t>(epochs);
                                       return true;
                                   });
            epochs_result != OptionParseResult::NoMatch) {
            if (epochs_result == OptionParseResult::Error)
                return false;
            continue;
        }

        if (const OptionParseResult removed_run_jitter =
                parse_value_option(i, s, "--run-jitter",
                                   [&](std::string_view) {
                                       fmt::print(stderr, "error: --run-jitter was removed; use --run with --kind=jitter\n");
                                       return false;
                                   });
            removed_run_jitter != OptionParseResult::NoMatch) {
            return false;
        }
        if (const OptionParseResult removed_jitter_filter =
                parse_value_option(i, s, "--jitter-filter",
                                   [&](std::string_view) {
                                       fmt::print(stderr, "error: --jitter-filter was removed; use --filter with --kind=jitter\n");
                                       return false;
                                   });
            removed_jitter_filter != OptionParseResult::NoMatch) {
            return false;
        }
        if (const OptionParseResult jitter_bins_result = parse_value_option(
                i, s, "--jitter-bins",
                [&](std::string_view value) {
                    if (!reject_duplicate_option(seen_jitter_bins, "--jitter-bins"))
                        return false;
                    std::uint64_t bins = 0;
                    if (!parse_u64_option("--jitter-bins", value, bins))
                        return false;
                    if (bins == 0 || bins > kMaxJitterBins) {
                        fmt::print(stderr, "error: --jitter-bins must be between 1 and {}, got: '{}'\n", kMaxJitterBins, value);
                        return false;
                    }
                    opt.jitter_bins = static_cast<int>(bins);
                    return true;
                });
            jitter_bins_result != OptionParseResult::NoMatch) {
            if (jitter_bins_result == OptionParseResult::Error)
                return false;
            continue;
        }

        if (s.starts_with('-')) {
            fmt::print(stderr, "error: unknown option '{}'\n", s);
            return false;
        }
        fmt::print(stderr, "error: unexpected argument '{}'\n", s);
        return false;
    }

    opt.color_output       = !no_color_flag && !env_no_color() && !env_plain_output();
    opt.github_annotations = github_annotations_flag || env_github_actions();
    if (!seen_log_output) {
        opt.failure_logs = opt.output_mode != OutputMode::Full;
    }

    for (std::size_t i = start; i < args.size(); ++i) {
        if (args[i] && !omit_replay_argument[i]) {
            opt.invocation_arguments.emplace_back(args[i]);
        }
    }

    if (opt.bench_cfg.max_total_time_s > 0.0 && opt.bench_cfg.min_total_time_s > opt.bench_cfg.max_total_time_s) {
        fmt::print(stderr, "error: --bench-min-total-time-s must be <= --bench-max-total-time-s ({} > {})\n",
                   opt.bench_cfg.min_total_time_s, opt.bench_cfg.max_total_time_s);
        return false;
    }

    if (opt.bench_table && opt.kind == KindFilter::Jitter) {
        fmt::print(stderr, "error: --bench-table requires --kind=bench or --kind=all\n");
        return false;
    }

    if (wants_list_selected &&
        (wants_list_tests || wants_list_meta || wants_list_json || wants_list_death || wants_list_benches || wants_list_tags)) {
        fmt::print(stderr, "error: --list-selected cannot be combined with another listing mode\n");
        return false;
    }

    if (wants_list_tags && (wants_list_tests || wants_list_meta || wants_list_json || wants_list_death || wants_list_benches)) {
        fmt::print(stderr, "error: --list-tags cannot be combined with another listing mode\n");
        return false;
    }

    if (wants_help)
        opt.mode = Mode::Help;
    else if (wants_list_selected)
        opt.mode = Mode::ListSelected;
    else if (wants_list_tags)
        opt.mode = Mode::ListTags;
    else if (wants_list_tests)
        opt.mode = Mode::ListTests;
    else if (wants_list_meta)
        opt.mode = Mode::ListMeta;
    else if (wants_list_json)
        opt.mode = Mode::ListJson;
    else if (wants_list_death)
        opt.mode = Mode::ListDeath;
    else if (wants_list_benches)
        opt.mode = Mode::ListBenches;
    else
        opt.mode = Mode::Execute;

    if (opt.shuffle)
        opt.shuffle_seed = opt.seed_provided ? opt.seed_value : make_random_seed();

    if (opt.exact_run && opt.mode != Mode::Execute) {
        fmt::print(stderr, "error: discovered cases require execution mode\n");
        return false;
    }

    if ((opt.death_watchdog || opt.death_wide) && !opt.death_test_marker) {
        fmt::print(stderr, "error: death-test protocol requires a marker\n");
        return false;
    }
    if (opt.death_test_marker && (opt.mode != Mode::Execute || !opt.run_name || !opt.include_death || opt.repeat_n != 1)) {
        fmt::print(stderr, "error: death-test protocol requires one --run case with --include-death\n");
        return false;
    }

    out_opt = std::move(opt);
    return true;
}

} // namespace gentest::runner
