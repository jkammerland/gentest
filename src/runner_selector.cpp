#include "runner_selector.h"

#include "gentest/detail/utf8.h"
#include "runner_tag_utils.h"

#include <algorithm>

namespace gentest::runner {

namespace {

bool case_is_test(const gentest::Case &c) { return !c.is_benchmark && !c.is_jitter; }

bool case_matches_kind(const gentest::Case &c, KindFilter kind) {
    switch (kind) {
    case KindFilter::All: return true;
    case KindFilter::Test: return case_is_test(c);
    case KindFilter::Bench: return c.is_benchmark;
    case KindFilter::Jitter: return c.is_jitter;
    }
    return true;
}

// '?' and '*' move over whole UTF-8 characters. A malformed byte counts as one.
std::size_t character_width(std::string_view text, std::size_t position) { return gentest::detail::decodeUtf8(text, position).width; }

bool wildcard_match(std::string_view text, std::string_view pattern) {
    std::size_t ti = 0, pi = 0, star = std::string_view::npos, mark = 0;
    while (ti < text.size()) {
        // Test '*' before the literal comparison: a pattern star facing a literal '*' in the
        // name must still become a backtrack point instead of being consumed as a literal.
        if (pi < pattern.size() && pattern[pi] == '*') {
            star = pi++;
            mark = ti;
            continue;
        }
        if (pi < pattern.size() && (pattern[pi] == '?' || pattern[pi] == text[ti])) {
            ti += pattern[pi] == '?' ? character_width(text, ti) : 1;
            ++pi;
            continue;
        }
        if (star != std::string_view::npos) {
            pi = star + 1;
            mark += character_width(text, mark);
            ti = mark;
            continue;
        }
        return false;
    }
    while (pi < pattern.size() && pattern[pi] == '*')
        ++pi;
    return pi == pattern.size();
}

void split_selected_cases(std::span<const gentest::Case> cases, const std::vector<std::size_t> &idxs, SelectionResult &out) {
    out.test_idxs.reserve(idxs.size());
    out.bench_idxs.reserve(idxs.size());
    out.jitter_idxs.reserve(idxs.size());
    for (auto idx : idxs) {
        if (cases[idx].is_benchmark)
            out.bench_idxs.push_back(idx);
        else if (cases[idx].is_jitter)
            out.jitter_idxs.push_back(idx);
        else
            out.test_idxs.push_back(idx);
    }
}

} // namespace

std::string_view kind_to_string(KindFilter kind) {
    switch (kind) {
    case KindFilter::All: return "all";
    case KindFilter::Test: return "test";
    case KindFilter::Bench: return "bench";
    case KindFilter::Jitter: return "jitter";
    }
    return "all";
}

SelectionResult select_cases(std::span<const gentest::Case> cases, const CliOptions &opt) {
    SelectionResult          result;
    std::vector<std::size_t> idxs;
    result.has_selection = (opt.run_name != nullptr) || (opt.filter_pat != nullptr) || !opt.include_tags.empty() ||
                           !opt.exclude_tags.empty() || !opt.exclude_patterns.empty();

    const bool exact_registration = opt.exact_run || opt.death_test_marker;
    if (opt.run_name) {
        const std::string_view requested_name = opt.run_name;

        std::vector<std::size_t> exact_matches;
        std::vector<std::size_t> exact_kind_matches;
        for (std::size_t i = 0; i < cases.size(); ++i) {
            if (cases[i].name != requested_name)
                continue;
            exact_matches.push_back(i);
            if (case_matches_kind(cases[i], opt.kind))
                exact_kind_matches.push_back(i);
        }

        if (!exact_matches.empty()) {
            if (exact_kind_matches.empty()) {
                result.status = SelectionStatus::KindMismatch;
                return result;
            }
            if (exact_kind_matches.size() > 1) {
                result.status            = SelectionStatus::Ambiguous;
                result.ambiguous_matches = std::move(exact_kind_matches);
                return result;
            }

            // A saved registration fixes both the name and how the case must be launched.
            const auto idx = exact_kind_matches.front();
            if (exact_registration && cases[idx].is_death != (opt.death_test_marker != nullptr)) {
                result.status = SelectionStatus::RegistrationTypeMismatch;
                return result;
            }
            idxs.push_back(idx);
        } else if (exact_registration) {
            // Build-system registrations name one exact case. A stale entry
            // must never launch another case that happens to share its suffix.
            result.status = SelectionStatus::CaseNotFound;
            return result;
        } else {
            std::vector<std::size_t> suffix_matches;
            std::vector<std::size_t> suffix_kind_matches;
            for (std::size_t i = 0; i < cases.size(); ++i) {
                if (cases[i].name.size() < requested_name.size())
                    continue;
                if (!cases[i].name.ends_with(requested_name))
                    continue;
                suffix_matches.push_back(i);
                if (case_matches_kind(cases[i], opt.kind))
                    suffix_kind_matches.push_back(i);
            }
            if (suffix_matches.empty()) {
                result.status = SelectionStatus::CaseNotFound;
                return result;
            }
            if (suffix_kind_matches.empty()) {
                result.status = SelectionStatus::KindMismatch;
                return result;
            }
            if (suffix_kind_matches.size() > 1) {
                result.status            = SelectionStatus::Ambiguous;
                result.ambiguous_matches = std::move(suffix_kind_matches);
                return result;
            }
            idxs.push_back(suffix_kind_matches.front());
        }
    } else if (opt.filter_pat) {
        for (std::size_t i = 0; i < cases.size(); ++i) {
            if (wildcard_match(cases[i].name, opt.filter_pat))
                idxs.push_back(i);
        }
    } else {
        idxs.resize(cases.size());
        for (std::size_t i = 0; i < cases.size(); ++i)
            idxs[i] = i;
    }

    {
        std::vector<std::size_t> kept;
        kept.reserve(idxs.size());
        for (auto idx : idxs) {
            if (case_matches_kind(cases[idx], opt.kind))
                kept.push_back(idx);
        }
        idxs = std::move(kept);
    }

    if (idxs.empty()) {
        if (opt.filter_pat && opt.kind == KindFilter::Bench) {
            result.status = SelectionStatus::FilterNoBenchMatch;
            return result;
        }
        if (opt.filter_pat && opt.kind == KindFilter::Jitter) {
            result.status = SelectionStatus::FilterNoJitterMatch;
            return result;
        }
        result.status = SelectionStatus::ZeroSelected;
        return result;
    }

    // Intersect name/kind selection with the include-tag union, then apply all exclusions.
    std::erase_if(idxs, [&](std::size_t idx) {
        const auto &test = cases[idx];
        const bool  included =
            opt.include_tags.empty() || std::ranges::any_of(opt.include_tags, [&](auto tag) { return has_tag_ci(test, tag); });
        const bool excluded_tag = std::ranges::any_of(opt.exclude_tags, [&](auto tag) { return has_tag_ci(test, tag); });
        const bool excluded_name =
            std::ranges::any_of(opt.exclude_patterns, [&](auto pattern) { return wildcard_match(test.name, pattern); });
        return !included || excluded_tag || excluded_name;
    });
    if (idxs.empty()) {
        result.status = exact_registration ? SelectionStatus::ExactRunExcluded : SelectionStatus::ZeroSelected;
        return result;
    }

    if (!opt.include_death) {
        std::vector<std::size_t> kept;
        kept.reserve(idxs.size());
        for (auto idx : idxs) {
            if (cases[idx].is_death) {
                ++result.filtered_death;
                continue;
            }
            kept.push_back(idx);
        }
        if (kept.empty() && result.filtered_death > 0) {
            result.status = opt.run_name ? SelectionStatus::DeathExcludedRun : SelectionStatus::DeathExcludedAll;
            return result;
        }
        idxs = std::move(kept);
    }

    result.status = SelectionStatus::Ok;
    result.idxs   = idxs;
    split_selected_cases(cases, idxs, result);
    return result;
}

} // namespace gentest::runner
