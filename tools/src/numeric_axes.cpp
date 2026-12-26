#include "numeric_axes.hpp"

#include "validate.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fmt/format.h>
#include <limits>
#include <string_view>
#include <system_error>
#include <utility>

namespace gentest::codegen {
namespace {

// Numeric axis generators (range/linspace/geom/logspace) are expanded while
// generating code, so their bounds must be numeric literals. Parse the whole
// literal or nothing: a partially parsed bound silently changes the cases.
std::string_view trim_axis_text(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
        text.remove_suffix(1);
    }
    return text;
}

// Splits an optional sign from a literal and drops C++14 digit separators.
// Returns false when a separator is not between two digits.
bool split_axis_literal(std::string_view text, bool &negative, std::string &digits) {
    text     = trim_axis_text(text);
    negative = false;
    if (!text.empty() && (text.front() == '-' || text.front() == '+')) {
        negative = text.front() == '-';
        text.remove_prefix(1);
        text = trim_axis_text(text);
    }
    digits.clear();
    digits.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\'') {
            digits.push_back(text[i]);
            continue;
        }
        if (i == 0 || i + 1 >= text.size() || std::isxdigit(static_cast<unsigned char>(text[i - 1])) == 0 ||
            std::isxdigit(static_cast<unsigned char>(text[i + 1])) == 0) {
            return false;
        }
    }
    return !digits.empty();
}

// Decimal, hexadecimal, binary and octal integer literals with digit
// separators and u/l/ll/z suffixes, when the value fits in long long.
std::optional<long long> parse_axis_integer_literal(std::string_view text) {
    bool        negative = false;
    std::string digits;
    if (!split_axis_literal(text, negative, digits)) {
        return std::nullopt;
    }
    std::string_view body = digits;
    int              base = 10;
    if (body.size() > 2 && body[0] == '0' && (body[1] == 'x' || body[1] == 'X')) {
        base = 16;
        body.remove_prefix(2);
    } else if (body.size() > 2 && body[0] == '0' && (body[1] == 'b' || body[1] == 'B')) {
        base = 2;
        body.remove_prefix(2);
    } else if (body.size() > 1 && body[0] == '0') {
        // The leading zero can be the only digit before a suffix.
        base = 8;
    }

    unsigned long long magnitude = 0;
    const auto [end, error]      = std::from_chars(body.data(), body.data() + body.size(), magnitude, base);
    if (error != std::errc{}) {
        return std::nullopt;
    }

    // Unsigned can precede or follow a single size suffix. Long long
    // requires matching case, so neither 0uu nor 1lL is an integer literal.
    std::string_view suffix(end, body.data() + body.size());
    if (suffix.starts_with('u') || suffix.starts_with('U')) {
        suffix.remove_prefix(1);
    } else if (suffix.ends_with('u') || suffix.ends_with('U')) {
        suffix.remove_suffix(1);
    }
    if (!suffix.empty() && suffix != "l" && suffix != "L" && suffix != "ll" && suffix != "LL" && suffix != "z" && suffix != "Z") {
        return std::nullopt;
    }
    constexpr auto max_positive = static_cast<unsigned long long>(std::numeric_limits<long long>::max());
    if (negative) {
        if (magnitude > max_positive + 1ULL) {
            return std::nullopt;
        }
        return magnitude == max_positive + 1ULL ? std::numeric_limits<long long>::min() : -static_cast<long long>(magnitude);
    }
    if (magnitude > max_positive) {
        return std::nullopt;
    }
    return static_cast<long long>(magnitude);
}

// Integer literals plus decimal/hexadecimal floating literals with an optional
// exponent and f/l suffix. Names, expressions, inf and nan are rejected.
std::optional<double> parse_axis_floating_literal(std::string_view text) {
    if (const auto integer = parse_axis_integer_literal(text); integer.has_value()) {
        return static_cast<double>(*integer);
    }
    bool        negative = false;
    std::string digits;
    if (!split_axis_literal(text, negative, digits)) {
        return std::nullopt;
    }
    if (std::isdigit(static_cast<unsigned char>(digits.front())) == 0 && digits.front() != '.') {
        return std::nullopt;
    }
    const bool hexadecimal  = digits.size() > 2 && digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X');
    const bool has_exponent = digits.find_first_of(hexadecimal ? "pP" : "eE") != std::string::npos;
    const char last         = digits.back();
    if ((last == 'f' || last == 'F' || last == 'l' || last == 'L') && (!hexadecimal || has_exponent)) {
        digits.pop_back();
    }
    if (digits.empty() || (hexadecimal && !has_exponent)) {
        return std::nullopt;
    }
    char        *end   = nullptr;
    const double value = std::strtod(digits.c_str(), &end);
    if (end != digits.c_str() + digits.size() || !std::isfinite(value)) {
        return std::nullopt;
    }
    return negative ? -value : value;
}

// An integer bound may be written as a floating literal with an integral
// value, for example a count of 1e3.
std::optional<long long> parse_axis_integer(std::string_view text) {
    if (const auto integer = parse_axis_integer_literal(text); integer.has_value()) {
        return integer;
    }
    const auto floating = parse_axis_floating_literal(text);
    if (!floating.has_value() || std::trunc(*floating) != *floating || std::abs(*floating) >= 9.2e18) {
        return std::nullopt;
    }
    return static_cast<long long>(*floating);
}

// Upper bound for one generated axis; anything larger is a mistyped bound.
constexpr std::size_t kMaxAxisValues = 1'000'000;

// Divide the distance before multiplying by the index. The unsigned distance
// spans the full signed range, and both remainder factors are below kMaxAxisValues.
long long integer_linspace(long long start, long long end, unsigned long long index, unsigned long long intervals) {
    if (start > end) {
        std::swap(start, end);
        index = intervals - index;
    }

    const auto first     = static_cast<unsigned long long>(start);
    const auto distance  = static_cast<unsigned long long>(end) - first;
    const auto remainder = (distance % intervals) * index;
    const auto floor     = static_cast<long long>(first + (distance / intervals) * index + remainder / intervals);

    // Round ties away from zero, as for std::llround.
    const auto twice_fraction = 2 * (remainder % intervals);
    return floor + (twice_fraction > intervals || (twice_fraction == intervals && floor >= 0));
}

std::optional<long long> checked_multiply(long long left, long long right) {
    const auto magnitude = [](long long value) {
        return value < 0 ? 0ULL - static_cast<unsigned long long>(value) : static_cast<unsigned long long>(value);
    };
    const bool negative = (left < 0) != (right < 0);
    const auto limit    = static_cast<unsigned long long>(std::numeric_limits<long long>::max()) + (negative ? 1ULL : 0ULL);
    if (left != 0 && magnitude(right) > limit / magnitude(left)) {
        return std::nullopt;
    }

    const auto product = magnitude(left) * magnitude(right);
    return static_cast<long long>(negative ? 0ULL - product : product);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the usual order of a power
std::optional<long long> checked_power(long long base, long long exponent) {
    long long result = 1;
    for (;;) {
        if (exponent % 2 != 0) {
            const auto product = checked_multiply(result, base);
            if (!product) {
                return std::nullopt;
            }
            result = *product;
        }
        exponent /= 2;
        if (exponent == 0) {
            return result;
        }
        const auto square = checked_multiply(base, base);
        if (!square) {
            return std::nullopt;
        }
        base = *square;
    }
}

struct AxisGenerator {
    std::string_view                                origin;
    const std::string                              &name;
    const std::function<void(const std::string &)> &report;

    void report_axis_literal(std::string_view role, std::string_view text, std::string_view expected) const {
        report(fmt::format("{} for '{}': {} '{}' is not {}; parameter values are computed during code generation, so named constants and "
                           "expressions are not supported",
                           origin, name, role, text, expected));
    }

    std::optional<long long> axis_int(std::string_view role, std::string_view text) const {
        auto value = parse_axis_integer(text);
        if (!value) {
            report_axis_literal(role, text, "an integer literal that fits in 'long long'");
        }
        return value;
    }

    std::optional<double> axis_double(std::string_view role, std::string_view text) const {
        auto value = parse_axis_floating_literal(text);
        if (!value) {
            report_axis_literal(role, text, "a finite numeric literal");
        }
        return value;
    }

    void axis_too_large() const { report(fmt::format("{} for '{}' expands to more than {} values", origin, name, kMaxAxisValues)); }

    std::optional<long long> axis_count(std::string_view text) const {
        auto count = axis_int("count", text);
        if (!count) {
            return std::nullopt;
        }
        if (*count < 1) {
            count = 1;
        }
        if (std::cmp_greater(*count, kMaxAxisValues)) {
            axis_too_large();
            return std::nullopt;
        }
        return count;
    }

    static std::string fmt_double(double v) {
        char buf[64];
        (void)std::snprintf(buf, sizeof(buf), "%.17g", v);
        return {buf};
    }

    bool expand(const AttributeSummary::RangeSpec &rs, AxisNumberKind kind, std::vector<std::string> &axis) const {
        if (kind == AxisNumberKind::Integer) {
            const auto start = axis_int("start", rs.start);
            const auto step  = axis_int("step", rs.step);
            const auto end   = axis_int("end", rs.end);
            if (!start || !step || !end) {
                return false;
            }

            const long long a  = *start;
            const long long st = *step == 0 ? 1 : *step;
            const long long b  = *end;
            if ((st > 0 && a > b) || (st < 0 && a < b)) {
                report(fmt::format("parameters_range for '{}' has inconsistent bounds", rs.name));
                return false;
            }

            // Distances are computed in unsigned arithmetic so a bound near
            // the limits of long long cannot overflow the loop variable.
            const auto magnitude = st > 0 ? static_cast<unsigned long long>(st) : 0ULL - static_cast<unsigned long long>(st);
            for (long long v = a;;) {
                if (axis.size() >= kMaxAxisValues) {
                    axis_too_large();
                    return false;
                }
                axis.push_back(std::to_string(v));
                const auto remaining = st > 0 ? static_cast<unsigned long long>(b) - static_cast<unsigned long long>(v)
                                              : static_cast<unsigned long long>(v) - static_cast<unsigned long long>(b);
                if (remaining < magnitude) {
                    break;
                }
                v += st;
            }
        } else {
            const auto start = axis_double("start", rs.start);
            const auto step  = axis_double("step", rs.step);
            const auto end   = axis_double("end", rs.end);
            if (!start || !step || !end) {
                return false;
            }

            const double a  = *start;
            const double st = *step == 0.0 ? 1.0 : *step;
            const double b  = *end;
            if ((st > 0.0 && a > b) || (st < 0.0 && a < b)) {
                report(fmt::format("parameters_range for '{}' has inconsistent bounds", rs.name));
                return false;
            }

            // The input bounds also round. Cap that allowance relative to the
            // step, keeping at least half the precision of a double in step units.
            constexpr double epsilon   = std::numeric_limits<double>::epsilon();
            const double     rounding  = 4.0 * epsilon * std::max(std::abs(a), std::abs(b));
            const double     tolerance = std::clamp(rounding, std::abs(st) * 1e-12, std::abs(st) * std::sqrt(epsilon));
            for (std::size_t i = 0;; ++i) {
                const double v = a + st * static_cast<double>(i);
                if (!std::isfinite(v)) {
                    report(fmt::format("parameters_range for '{}' produced a non-finite value", rs.name));
                    return false;
                }
                const double remaining = st > 0.0 ? b - v : v - b;
                if (remaining < -tolerance) {
                    break;
                }
                if (axis.size() >= kMaxAxisValues) {
                    axis_too_large();
                    return false;
                }
                if (remaining <= tolerance) {
                    // A step wider than the whole interval yields only the start.
                    axis.push_back(fmt_double(i == 0 ? a : b));
                    break;
                }
                axis.push_back(fmt_double(v));
            }
        }
        return true;
    }

    bool expand(const AttributeSummary::LinspaceSpec &ls, AxisNumberKind kind, std::vector<std::string> &axis) const {
        const auto count = axis_count(ls.count);
        if (!count) {
            return false;
        }

        const long long n = *count;
        if (kind == AxisNumberKind::Integer) {
            const auto start = axis_int("start", ls.start);
            const auto end   = axis_int("end", ls.end);
            if (!start || !end) {
                return false;
            }

            const long long a = *start;
            const long long b = *end;
            if (n == 1) {
                axis.push_back(std::to_string(a));
            } else {
                const auto intervals = static_cast<unsigned long long>(n - 1);
                for (unsigned long long i = 0; i <= intervals; ++i) {
                    axis.push_back(std::to_string(integer_linspace(a, b, i, intervals)));
                }
            }
        } else {
            const auto start = axis_double("start", ls.start);
            const auto end   = axis_double("end", ls.end);
            if (!start || !end) {
                return false;
            }

            const double a = *start;
            const double b = *end;
            if (n == 1) {
                axis.push_back(fmt_double(a));
            } else {
                // The distance between two finite bounds can overflow.
                const auto   intervals = static_cast<double>(n - 1);
                const double step      = (b - a) / intervals;
                for (long long i = 0; i + 1 < n; ++i) {
                    const auto   index    = static_cast<double>(i);
                    const double fraction = index / intervals;
                    axis.push_back(fmt_double(std::isfinite(step) ? a + step * index : a * (1.0 - fraction) + b * fraction));
                }
                axis.push_back(fmt_double(b));
            }
        }
        return true;
    }

    bool expand(const AttributeSummary::GeomSpec &gs, AxisNumberKind kind, std::vector<std::string> &axis) const {
        const auto count  = axis_count(gs.count);
        const auto start  = axis_double("start", gs.start);
        const auto factor = axis_double("factor", gs.factor);
        if (!count || !start || !factor) {
            return false;
        }

        const auto out_of_range = [&] {
            report(fmt::format("parameters_geom for '{}' produced a value outside the representable range", gs.name));
            return false;
        };
        const auto integer_start  = parse_axis_integer(gs.start);
        const auto integer_factor = parse_axis_integer(gs.factor);

        // A double holds only integers up to 2^53 exactly.
        if (kind == AxisNumberKind::Integer && integer_start && integer_factor) {
            for (auto value = integer_start;;) {
                axis.push_back(std::to_string(*value));
                if (std::cmp_equal(axis.size(), *count)) {
                    return true;
                }
                value = checked_multiply(*value, *integer_factor);
                if (!value) {
                    return out_of_range();
                }
            }
        }

        double v = *start;
        for (long long i = 0; i < *count; ++i) {
            if (!std::isfinite(v) || (kind == AxisNumberKind::Integer && std::abs(v) >= 9.2e18)) {
                return out_of_range();
            }
            if (i == 0 && kind == AxisNumberKind::Integer && integer_start) {
                axis.push_back(std::to_string(*integer_start));
            } else {
                axis.push_back(kind == AxisNumberKind::Integer ? std::to_string(static_cast<long long>(std::llround(v))) : fmt_double(v));
            }
            v *= *factor;
        }
        return true;
    }

    bool expand(const AttributeSummary::LogspaceSpec &ls, AxisNumberKind kind, std::vector<std::string> &axis) const {
        const auto count = axis_count(ls.count);
        const auto base  = ls.base.empty() ? std::optional<double>{10.0} : axis_double("base", ls.base);
        const auto aexp  = axis_double("start exponent", ls.start_exp);
        const auto bexp  = axis_double("end exponent", ls.end_exp);
        if (!count || !base || !aexp || !bexp) {
            return false;
        }

        const auto integer_base = ls.base.empty() ? std::optional<long long>{10} : parse_axis_integer(ls.base);
        const auto first        = parse_axis_integer(ls.start_exp);
        const auto last         = parse_axis_integer(ls.end_exp);

        const long long n    = *count;
        const double    step = n == 1 ? 0.0 : (*bexp - *aexp) / static_cast<double>(n - 1);

        // Whole powers of an integer stay exact above 2^53. The limit on the
        // exponents only keeps their distance from overflowing.
        constexpr long long max_exponent = 1'000'000;
        const bool exact = kind == AxisNumberKind::Integer && integer_base && first && last && std::max(*first, *last) <= max_exponent &&
                           std::min(*first, *last) >= -max_exponent;
        const auto exact_power = [&](long long index) -> std::optional<long long> {
            const long long intervals = std::max(n - 1, 1LL);
            const long long distance  = exact ? (*last - *first) * index : 0;
            if (!exact || distance % intervals != 0 || *first + distance / intervals < 0) {
                return std::nullopt;
            }
            return checked_power(*integer_base, *first + distance / intervals);
        };

        for (long long i = 0; i < n; ++i) {
            if (const auto power = exact_power(i)) {
                axis.push_back(std::to_string(*power));
                continue;
            }
            const double val = std::pow(*base, i > 0 && i + 1 == n ? *bexp : *aexp + step * static_cast<double>(i));
            if (!std::isfinite(val) || (kind == AxisNumberKind::Integer && std::abs(val) >= 9.2e18)) {
                report(fmt::format("logspace for '{}' produced a value outside the representable range", ls.name));
                return false;
            }
            axis.push_back(kind == AxisNumberKind::Integer ? std::to_string(static_cast<long long>(std::llround(val))) : fmt_double(val));
        }
        return true;
    }
};
} // namespace

std::optional<std::vector<ScalarAxis>> expand_scalar_axes(const AttributeSummary &summary, const std::map<std::string, AxisType> &types,
                                                          const std::function<void(const std::string &)> &report) {
    std::vector<ScalarAxis> axes;
    axes.reserve(summary.parameter_sets.size() + summary.parameter_ranges.size() + summary.parameter_linspaces.size() +
                 summary.parameter_geoms.size() + summary.parameter_logspaces.size());
    for (const auto &set : summary.parameter_sets) {
        axes.push_back({.name = set.param_name, .values = set.values});
    }

    const auto append = [&](std::string_view origin, const auto &specs) {
        for (const auto &spec : specs) {
            const auto &type = types.at(spec.name);
            if (type.kind == AxisNumberKind::Unsupported) {
                report(fmt::format("{} not supported for parameter type '{}' (parameter '{}'); expected an integer or floating-point type",
                                   origin, type.spelling, spec.name));
                return false;
            }

            ScalarAxis          axis{.name = spec.name, .values = {}, .numeric = true};
            const AxisGenerator generator{origin, spec.name, report};
            if (!generator.expand(spec, type.kind, axis.values)) {
                return false;
            }
            axes.push_back(std::move(axis));
        }
        return true;
    };

    if (!append("parameters_range", summary.parameter_ranges) || !append("parameters_linspace", summary.parameter_linspaces) ||
        !append("parameters_geom", summary.parameter_geoms) || !append("logspace", summary.parameter_logspaces)) {
        return std::nullopt;
    }
    return axes;
}
} // namespace gentest::codegen
