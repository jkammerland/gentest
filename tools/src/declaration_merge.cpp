#include "declaration_merge.hpp"

#include "discovery.hpp"
#include "log.hpp"

#include <algorithm>
#include <map>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace gentest::codegen {
namespace {

template <typename Item> void report_conflict(std::string_view message, const Item &first, const Item &candidate) {
    const auto context = [](const Item &item) {
        return item.scan_context.empty() ? fmt::format("input {}", item.scan_slot) : item.scan_context;
    };
    log_err("gentest_codegen: {}:\n  {}:{} [{}]\n  {}:{} [{}]\n", message, first.filename, first.line, context(first), candidate.filename,
            candidate.line, context(candidate));
}

// File identities can contain device/inode numbers. Prefer stable slot and
// source coordinates when selecting the registration owner.
template <typename Item> auto owner_key(const Item &item) {
    return std::tie(item.scan_slot, item.filename, item.line, item.tu_filename, item.declaration_site_key);
}

bool merge_fixtures(const std::vector<FixtureDeclInfo> &fixtures, std::vector<FixtureDeclInfo> &canonical) {
    const auto semantics = [](const FixtureDeclInfo &item) {
        return std::tie(item.entity_key, item.odr_hash, item.qualified_name, item.suite_name, item.scope, item.base_name);
    };

    std::map<std::string_view, const FixtureDeclInfo *> sites;
    std::map<std::string_view, const FixtureDeclInfo *> owners;
    bool                                                ok = true;
    for (const auto &fixture : fixtures) {
        auto [site, inserted] = sites.emplace(fixture.declaration_site_key, &fixture);
        if (!inserted && semantics(*site->second) != semantics(fixture)) {
            report_conflict("header fixture declaration differs between compile contexts", *site->second, fixture);
            ok = false;
        }
        auto &owner = owners[fixture.entity_key];
        if (!owner || owner_key(fixture) < owner_key(*owner))
            owner = &fixture;
    }
    if (!ok)
        return false;

    for (const auto &[_, candidate] : sites) {
        const auto &owner = *owners.at(candidate->entity_key);
        if (semantics(*candidate) != semantics(owner)) {
            report_conflict("annotated fixture redeclarations differ", owner, *candidate);
            ok = false;
        }
    }
    for (const auto &[_, owner] : owners) {
        canonical.push_back(*owner);
        canonical.back().registration_header = owner->filename;
    }
    return ok;
}

// Keep user-provided strings and lists as separate fields. Only registration
// semantics belong here, never the source location or selected include paths.
auto case_key(const TestCaseInfo &item) {
    return std::tie(item.canonical_signature, item.linkage, item.entity_key, item.qualified_name, item.display_name, item.base_name,
                    item.suite_name, item.call_arguments, item.fixture_qualified_name, item.fixture_lifetime, item.is_benchmark,
                    item.is_jitter, item.is_baseline, item.returns_value, item.returns_async, item.items_per_call, item.should_skip,
                    item.skip_reason, item.owner, item.benchmark.once, item.benchmark.supplied_time, item.benchmark.warmup_epochs,
                    item.inline_namespace_indices, item.is_death, item.death_parameters.template_parameters,
                    item.death_parameters.declarations, item.tags, item.requirements, item.template_args, item.free_fixture_types,
                    item.free_fixture_emit_types, item.free_fixture_entity_keys, item.free_fixture_required_scopes, item.free_fixtures,
                    item.free_call_args);
}

struct Occurrence {
    const TestCaseInfo      &item;
    decltype(case_key(item)) key = case_key(item);
};
using Inventory = std::vector<const Occurrence *>;
using BySlot    = std::map<std::size_t, Inventory>;

bool same_key(const Occurrence *a, const Occurrence *b) { return a->key == b->key; }

bool validate_contexts(BySlot &slots, bool unique) {
    const auto &first = slots.begin()->second;
    bool        ok    = true;
    for (auto &[_, inventory] : slots) {
        std::ranges::sort(inventory, {}, &Occurrence::key);
        if (unique) {
            const auto tail = std::ranges::unique(inventory, same_key);
            inventory.erase(tail.begin(), tail.end());
        }
        if (&inventory != &first && !std::ranges::equal(first, inventory, same_key)) {
            report_conflict("header declaration differs between compile contexts", first.front()->item, inventory.front()->item);
            ok = false;
        }
    }
    return ok;
}

void register_owner(TestCaseInfo &item) {
    auto &headers = item.registration_headers;
    std::ranges::sort(headers);
    const auto tail = std::ranges::unique(headers);
    headers.erase(tail.begin(), tail.end());
    if (!item.filename.empty()) {
        std::erase(headers, item.filename);
        headers.insert(headers.begin(), item.filename);
    }
}

bool merge_cases(const std::vector<TestCaseInfo> &cases, std::vector<TestCaseInfo> &canonical) {
    // Materialize each key once after fixture resolution. Sort pointers so
    // both the case and the fields referenced by its key stay in place.
    std::vector<Occurrence> occurrences;
    occurrences.reserve(cases.size());
    std::map<std::pair<std::string_view, std::string_view>, BySlot> contexts;
    std::map<std::string_view, BySlot>                              sites;
    for (const auto &item : cases) {
        const auto &entry = occurrences.emplace_back(Occurrence{.item = item});
        contexts[{item.qualified_name, item.base_name}][item.scan_slot].push_back(&entry);
        sites[item.declaration_site_key][item.scan_slot].push_back(&entry);
    }

    // Conditional declarations can move between token sites. Compare distinct
    // cases per context first, then compare each site's full expansion.
    bool ok = true;
    for (auto &[_, slots] : contexts) {
        if (slots.size() > 1 && !validate_contexts(slots, true))
            ok = false;
    }
    if (!ok)
        return false;

    std::map<std::string_view, const Inventory *> owners;
    for (auto &[_, slots] : sites) {
        if (!validate_contexts(slots, false)) {
            ok = false;
            continue;
        }
        const auto &candidate = slots.begin()->second;
        const auto &item      = candidate.front()->item;
        auto       &owner     = owners[item.entity_key];
        if (!owner || owner_key(item) < owner_key(owner->front()->item))
            owner = &candidate;
    }
    if (!ok)
        return false;

    for (const auto &[_, slots] : sites) {
        const auto &candidate = slots.begin()->second;
        const auto &owner     = *owners.at(candidate.front()->item.entity_key);
        if (!std::ranges::equal(owner, candidate, same_key)) {
            report_conflict("annotated redeclarations of one entity differ", owner.front()->item, candidate.front()->item);
            ok = false;
        }
    }
    if (!ok)
        return false;

    for (const auto &[_, owner] : owners) {
        for (const auto *entry : *owner) {
            canonical.push_back(entry->item);
            register_owner(canonical.back());
        }
    }
    return true;
}

} // namespace

bool merge_header_declaration_occurrences(std::vector<TestCaseInfo> &cases, std::vector<FixtureDeclInfo> &fixtures) {
    // Resolve against all context-local declarations before replacing them
    // with the single owner selected for each fixture.
    std::vector<FixtureDeclInfo> canonical_fixtures;
    std::vector<TestCaseInfo>    canonical_cases;
    if (!merge_fixtures(fixtures, canonical_fixtures) || !resolve_free_fixtures(cases, fixtures) || !merge_cases(cases, canonical_cases))
        return false;

    std::ranges::sort(canonical_cases, {}, &TestCaseInfo::display_name);
    std::ranges::sort(canonical_fixtures, [](const FixtureDeclInfo &lhs, const FixtureDeclInfo &rhs) {
        return std::tie(lhs.qualified_name, lhs.declaration_site_key, lhs.scan_slot) <
               std::tie(rhs.qualified_name, rhs.declaration_site_key, rhs.scan_slot);
    });
    cases    = std::move(canonical_cases);
    fixtures = std::move(canonical_fixtures);
    return true;
}

} // namespace gentest::codegen
