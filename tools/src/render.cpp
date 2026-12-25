// Implementation of rendering helpers for templates

#include "render.hpp"

#include <algorithm>
#include <cctype>
#include <fmt/format.h>
#include <fmt/ranges.h>
#include <map>
#include <set>
#include <string>
#include <utility>

namespace gentest::codegen::render {

std::string escape_string(std::string_view value, bool ascii_only) {
    std::string escaped;
    escaped.reserve(value.size());
    for (const char ch : value) {
        switch (ch) {
        case '\\': escaped += "\\\\"; break;
        case '\"': escaped += "\\\""; break;
        case '\n': escaped += "\\n"; break;
        case '\r': escaped += "\\r"; break;
        case '\t': escaped += "\\t"; break;
        default:
            // Three-digit octal escapes preserve bytes in C++ literals through
            // compiler character-set conversions and cannot absorb the next digit.
            if (const unsigned byte = static_cast<unsigned char>(ch); byte < 0x20U || byte == 0x7FU || (ascii_only && byte >= 0x80U)) {
                escaped.push_back('\\');
                escaped.push_back(static_cast<char>('0' + ((byte >> 6U) & 0x7U)));
                escaped.push_back(static_cast<char>('0' + ((byte >> 3U) & 0x7U)));
                escaped.push_back(static_cast<char>('0' + (byte & 0x7U)));
            } else {
                escaped.push_back(ch);
            }
            break;
        }
    }
    return escaped;
}

std::string_view render_forward_decls(const std::vector<TestCaseInfo> & /*cases*/, const std::string & /*tpl_line*/,
                                      const std::string & /*tpl_ns*/) {
    // Registration TUs include annotated declaration headers before wrappers.
    // Fixed return-type prototypes would incorrectly reject non-void cases.
    return {};
}

namespace {
template <typename... Args> inline void append_format(std::string &out, fmt::format_string<Args...> format_string, Args &&...args) {
    fmt::format_to(std::back_inserter(out), format_string, std::forward<Args>(args)...);
}

template <typename... Args> inline void append_format_runtime(std::string &out, const std::string &format_string, Args &&...args) {
    fmt::format_to(std::back_inserter(out), fmt::runtime(format_string), std::forward<Args>(args)...);
}
} // namespace

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
static std::string format_sv_array(const std::string &name, const std::vector<std::string> &values, const std::string &tpl_empty,
                                   const std::string &tpl_nonempty) {
    if (values.empty()) {
        std::string out;
        out.reserve(tpl_empty.size() + name.size() + 4);
        append_format_runtime(out, tpl_empty, fmt::arg("name", name));
        out.push_back('\n');
        return out;
    }
    std::string body;
    body.reserve(values.size() * 16);
    for (const auto &v : values)
        append_format(body, "    \"{}\",\n", escape_string(v));
    std::string out;
    out.reserve(tpl_nonempty.size() + body.size() + 32);
    append_format_runtime(out, tpl_nonempty, fmt::arg("count", values.size()), fmt::arg("name", name), fmt::arg("body", body));
    out.push_back('\n');
    return out;
}

TraitArrays render_trait_arrays(const std::vector<TestCaseInfo> &cases, const std::string &tpl_array_empty,
                                const std::string &tpl_array_nonempty) {
    TraitArrays out;
    for (std::size_t idx = 0; idx < cases.size(); ++idx) {
        const auto &test     = cases[idx];
        std::string tag_name = "kTags_" + std::to_string(idx);
        std::string req_name = "kReqs_" + std::to_string(idx);
        out.tag_names.emplace_back(tag_name);
        out.req_names.emplace_back(req_name);
        out.declarations += format_sv_array(tag_name, test.tags, tpl_array_empty, tpl_array_nonempty);
        out.declarations += format_sv_array(req_name, test.requirements, tpl_array_empty, tpl_array_nonempty);
    }
    return out;
}

namespace {
std::string_view fixture_lifetime_literal(FixtureLifetime lt) {
    switch (lt) {
    case FixtureLifetime::None: return "gentest::FixtureLifetime::None";
    case FixtureLifetime::MemberEphemeral: return "gentest::FixtureLifetime::MemberEphemeral";
    case FixtureLifetime::MemberSuite: return "gentest::FixtureLifetime::MemberSuite";
    case FixtureLifetime::MemberGlobal: return "gentest::FixtureLifetime::MemberGlobal";
    }
    return "gentest::FixtureLifetime::None";
}

FixtureLifetime shared_fixture_lifetime(FixtureScope scope) {
    switch (scope) {
    case FixtureScope::Suite: return FixtureLifetime::MemberSuite;
    case FixtureScope::Global: return FixtureLifetime::MemberGlobal;
    case FixtureScope::Local: return FixtureLifetime::None;
    }
    return FixtureLifetime::None;
}

std::pair<std::string, FixtureLifetime> case_grouping_fixture(const TestCaseInfo &test) {
    if (!test.fixture_qualified_name.empty()) {
        return {test.fixture_qualified_name, test.fixture_lifetime};
    }

    for (const auto &fixture : test.free_fixtures) {
        const auto lifetime = shared_fixture_lifetime(fixture.scope);
        if (lifetime != FixtureLifetime::None) {
            return {fixture.registry_name.empty() ? fixture.type_name : fixture.registry_name, lifetime};
        }
    }

    return {};
}

// Small helpers to simplify wrapper emission and avoid inline string assembly
enum class WrapperKind { Free, FreeWithFixtures, MemberEphemeral, MemberShared, MemberEphemeralWithFixtures, MemberSharedWithFixtures };

struct WrapperSpec {
    WrapperKind                 kind;
    std::string                 wrapper_name; // kCaseInvoke_N
    std::string                 callee;       // free function (qualified) or fixture type (qualified)
    std::string                 method;       // member method name (unqualified)
    std::vector<std::string>    namespace_parts;
    std::vector<std::size_t>    inline_namespace_indices;
    std::vector<FreeFixtureUse> fixtures;  // for FreeWithFixtures
    std::vector<FreeCallArg>    free_args; // for FreeWithFixtures
    DeathCallParameters         death_parameters;
    std::vector<std::string>    template_args;
    std::string                 value_args; // comma-separated value args (may be empty)
    std::string                 overload_pointer_type;
    bool                        overload_needs_object = false;
    bool                        method_is_template    = false;
    bool                        returns_value         = false; // whether to capture result
    bool                        returns_async         = false;
    bool                        is_measured           = false;
    bool                        is_death              = false;
};

std::string build_fixture_decls(const std::vector<FreeFixtureUse> &types) {
    std::string decls;
    decls.reserve(types.size() * 24);
    for (std::size_t i = 0; i < types.size(); ++i) {
        append_format(decls, "    auto fx{}_ = ::gentest::detail::FixtureHandle<{}>::empty();\n", i, types[i].type_name);
    }
    return decls;
}

bool has_local_fixture(const std::vector<FreeFixtureUse> &types) {
    return std::ranges::any_of(types, [](const FreeFixtureUse &fixture) { return fixture.scope == FixtureScope::Local; });
}

std::string build_fixture_inits(const std::vector<FreeFixtureUse> &types) {
    std::string inits;
    inits.reserve(types.size() * 48);
    for (std::size_t i = 0; i < types.size(); ++i) {
        const auto &fx = types[i];
        if (fx.scope == FixtureScope::Local) {
            append_format(inits, "    if (!gentest_init_fixture(fx{}_, \"{}\")) return;\n", i, escape_string(fx.type_name));
            continue;
        }
        const char       *scope_literal = (fx.scope == FixtureScope::Suite) ? "::gentest::detail::SharedFixtureScope::Suite"
                                                                            : "::gentest::detail::SharedFixtureScope::Global";
        const std::string suite_literal =
            (fx.scope == FixtureScope::Suite) ? ("\"" + escape_string(fx.suite_name) + "\"") : std::string("{}");
        const auto &registry_name = fx.registry_name.empty() ? fx.type_name : fx.registry_name;
        append_format(inits, "    if (!gentest_init_shared_fixture(fx{}_, {}, {}, \"{}\")) return;\n", i, scope_literal, suite_literal,
                      escape_string(registry_name));
    }
    return inits;
}

std::string build_fixture_async_inits(const std::vector<FreeFixtureUse> &types) {
    std::string inits;
    inits.reserve(types.size() * 56);
    for (std::size_t i = 0; i < types.size(); ++i) {
        const auto &fx = types[i];
        if (fx.scope == FixtureScope::Local) {
            append_format(inits, "    if (!gentest_init_fixture(fx{}_, \"{}\")) co_return;\n", i, escape_string(fx.type_name));
            continue;
        }
        const char       *scope_literal = (fx.scope == FixtureScope::Suite) ? "::gentest::detail::SharedFixtureScope::Suite"
                                                                            : "::gentest::detail::SharedFixtureScope::Global";
        const std::string suite_literal =
            (fx.scope == FixtureScope::Suite) ? ("\"" + escape_string(fx.suite_name) + "\"") : std::string("{}");
        const auto &registry_name = fx.registry_name.empty() ? fx.type_name : fx.registry_name;
        append_format(inits, "    if (!gentest_init_shared_fixture(fx{}_, {}, {}, \"{}\")) co_return;\n", i, scope_literal, suite_literal,
                      escape_string(registry_name));
    }
    return inits;
}

std::string build_fixture_setup(const std::vector<FreeFixtureUse> &types, std::string_view prefix = {}) {
    (void)types;
    std::string setup;
    setup.reserve(types.size() * 28);
    for (std::size_t i = 0; i < types.size(); ++i) {
        if (types[i].scope != FixtureScope::Local) {
            continue;
        }
        append_format(setup, "    gentest_maybe_setup({}fx{}_.ref());\n", prefix, i);
    }
    return setup;
}

std::string build_fixture_setup_flags(const std::vector<FreeFixtureUse> &types, std::string_view prefix = {}) {
    std::string flags;
    flags.reserve(types.size() * 40);
    for (std::size_t i = 0; i < types.size(); ++i) {
        if (types[i].scope != FixtureScope::Local) {
            continue;
        }
        append_format(flags, "    bool {}fx{}_teardown_armed = false;\n", prefix, i);
    }
    return flags;
}

std::string build_fixture_setup_tracked(const std::vector<FreeFixtureUse> &types, std::string_view fixture_prefix = {},
                                        std::string_view flag_prefix = {}) {
    std::string setup;
    setup.reserve(types.size() * 80);
    for (std::size_t i = 0; i < types.size(); ++i) {
        if (types[i].scope != FixtureScope::Local) {
            continue;
        }
        append_format(setup, "    {}fx{}_teardown_armed = true;\n", flag_prefix, i);
        append_format(setup, "    gentest_maybe_setup({}fx{}_.ref());\n", fixture_prefix, i);
    }
    return setup;
}

std::string build_fixture_teardown(const std::vector<FreeFixtureUse> &types, std::string_view prefix = {}) {
    (void)types;
    std::string td;
    td.reserve(types.size() * 30);
    for (std::size_t i = types.size(); i-- > 0;) {
        if (types[i].scope != FixtureScope::Local) {
            continue;
        }
        append_format(td, "    gentest_maybe_teardown({}fx{}_.ref());\n", prefix, i);
    }
    return td;
}

std::string build_fixture_teardown_guarded(const std::vector<FreeFixtureUse> &types, std::string_view prefix = {}) {
    std::string td;
    td.reserve(types.size() * 72);
    for (std::size_t i = types.size(); i-- > 0;) {
        if (types[i].scope != FixtureScope::Local) {
            continue;
        }
        append_format(td, "    if ({}fx{}_teardown_armed) cleanup.run({}fx{}_.ref());\n", prefix, i, prefix, i);
    }
    return td;
}

std::string build_fixture_async_setup_tracked(const std::vector<FreeFixtureUse> &types) {
    std::string setup;
    for (std::size_t i = 0; i < types.size(); ++i) {
        if (types[i].scope == FixtureScope::Local) {
            append_format(setup, "            guard.arm(fx{}_.ref());\n", i);
            append_format(setup, "            co_await gentest_maybe_async_setup(fx{}_.ref());\n", i);
        }
    }
    return setup;
}

std::string build_bound_arg_list(const std::vector<FreeCallArg> &bound_args, std::string_view fixture_prefix = {}) {
    std::string out;
    out.reserve(bound_args.size() * 12);
    for (std::size_t i = 0; i < bound_args.size(); ++i) {
        if (i)
            out += ", ";
        const auto &arg = bound_args[i];
        if (arg.kind == FreeCallArgKind::Fixture) {
            append_format(out, "{}fx{}_", fixture_prefix, arg.fixture_index);
            continue;
        }
        out += arg.value_expression;
    }
    return out;
}

std::string build_fixture_state_decls(const std::vector<FreeFixtureUse> &types) {
    std::string decls;
    decls.reserve(types.size() * 48);
    for (std::size_t i = 0; i < types.size(); ++i) {
        append_format(decls, "        ::gentest::detail::FixtureHandle<{}> fx{}_{{::gentest::detail::FixtureHandle<{}>::empty()}};\n",
                      types[i].type_name, i, types[i].type_name);
    }
    return decls;
}

std::string build_fixture_state_setup_flags(const std::vector<FreeFixtureUse> &types) {
    std::string flags;
    flags.reserve(types.size() * 44);
    for (std::size_t i = 0; i < types.size(); ++i) {
        if (types[i].scope != FixtureScope::Local) {
            continue;
        }
        append_format(flags, "        bool fx{}_teardown_armed = false;\n", i);
    }
    return flags;
}

std::string build_fixture_bench_inits(const std::vector<FreeFixtureUse> &types) {
    std::string inits;
    inits.reserve(types.size() * 56);
    for (std::size_t i = 0; i < types.size(); ++i) {
        const auto &fx = types[i];
        if (fx.scope == FixtureScope::Local) {
            append_format(inits, "            if (!gentest_init_fixture(bench_state.fx{}_, \"{}\")) return;\n", i,
                          escape_string(fx.type_name));
            continue;
        }
        const char       *scope_literal = (fx.scope == FixtureScope::Suite) ? "::gentest::detail::SharedFixtureScope::Suite"
                                                                            : "::gentest::detail::SharedFixtureScope::Global";
        const std::string suite_literal =
            (fx.scope == FixtureScope::Suite) ? ("\"" + escape_string(fx.suite_name) + "\"") : std::string("{}");
        const auto &registry_name = fx.registry_name.empty() ? fx.type_name : fx.registry_name;
        append_format(inits, "            if (!gentest_init_shared_fixture(bench_state.fx{}_, {}, {}, \"{}\")) return;\n", i, scope_literal,
                      suite_literal, escape_string(registry_name));
    }
    return inits;
}

// The qualified name may carry template arguments ("ns::S::m<std::string>"),
// so the method starts after the last "::" outside angle brackets.
std::string extract_method_name(std::string qualified) {
    std::size_t depth = 0;
    std::size_t start = 0;
    for (std::size_t i = 0; i < qualified.size(); ++i) {
        const char ch = qualified[i];
        if (ch == '<') {
            ++depth;
        } else if (ch == '>') {
            if (depth > 0) {
                --depth;
            }
        } else if (ch == ':' && depth == 0 && i + 1 < qualified.size() && qualified[i + 1] == ':') {
            start = i + 2;
            ++i;
        }
    }
    return qualified.substr(start);
}

std::string format_call_args(const std::string &value_args) {
    if (value_args.empty())
        return {"()"};
    std::string out;
    out.reserve(value_args.size() + 2);
    out.push_back('(');
    out.append(value_args);
    out.push_back(')');
    return out;
}

std::string qualify_global_name(const std::vector<std::string> &parts, std::string_view name) {
    std::string qualified = "::";
    for (const auto &part : parts) {
        qualified += part;
        qualified += "::";
    }
    qualified += name;
    return qualified;
}

std::string qualify_global_callee(std::string_view callee) {
    if (callee.starts_with("::")) {
        return std::string(callee);
    }
    std::string qualified = "::";
    qualified.append(callee);
    return qualified;
}

std::string wrap_in_namespaces(const WrapperSpec &spec, const std::string &body) {
    const auto &parts = spec.namespace_parts;
    if (parts.empty()) {
        return body;
    }
    std::string wrapped;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const auto is_inline = std::ranges::find(spec.inline_namespace_indices, i) != spec.inline_namespace_indices.end();
        append_format_runtime(wrapped, "{}namespace {} {{\n", is_inline ? "inline " : "", parts[i]);
    }
    wrapped += body;
    for (std::size_t i = parts.size(); i-- > 0;) {
        append_format_runtime(wrapped, "}} // namespace {}\n", parts[i]);
    }
    return wrapped;
}

std::string forward_param_expr(std::string_view name) { return fmt::format("static_cast<decltype({0})&&>({0})", name); }

std::string helper_name_for(const WrapperSpec &spec) {
    return "gentest_lookup_helper_" + spec.wrapper_name.substr(std::string_view("kCaseInvoke_").size());
}

std::string async_helper_name_for(const WrapperSpec &spec) {
    return "gentest_async_lookup_helper_" + spec.wrapper_name.substr(std::string_view("kCaseInvoke_").size());
}

// The user's parameter expressions are pasted into the helper body, so its own
// names must not hide a constant such as "self" from the case's namespace.
std::string build_helper_param_decls(const std::vector<FreeFixtureUse> &fixtures, bool include_self) {
    std::string params;
    bool        first = true;
    if (include_self) {
        params += "auto&& gentest_self";
        first = false;
    }
    for (std::size_t i = 0; i < fixtures.size(); ++i) {
        if (!first) {
            params += ", ";
        }
        append_format_runtime(params, "auto&& gentest_fx_{}", i);
        first = false;
    }
    return params;
}

std::string build_helper_bound_arg_list(const std::vector<FreeCallArg> &bound_args) {
    std::string out;
    for (std::size_t i = 0; i < bound_args.size(); ++i) {
        if (i) {
            out += ", ";
        }
        const auto &arg = bound_args[i];
        if (arg.kind == FreeCallArgKind::Fixture) {
            out += forward_param_expr(fmt::format("gentest_fx_{}", arg.fixture_index));
        } else {
            out += arg.value_expression;
        }
    }
    return out;
}

std::string build_helper_fixture_call_list(const std::vector<FreeFixtureUse> &fixtures, std::string_view prefix = {}) {
    std::string out;
    for (std::size_t i = 0; i < fixtures.size(); ++i) {
        if (i) {
            out += ", ";
        }
        append_format_runtime(out, "{}fx{}_", prefix, i);
    }
    return out;
}

std::string prepend_call_arg(std::string_view first_arg, const std::string &rest) {
    if (rest.empty()) {
        return std::string(first_arg);
    }
    return std::string(first_arg) + ", " + rest;
}

struct WrapperCall {
    std::string target;
    std::string arguments;
};

void append_sync_result_check(std::string &helper, const WrapperSpec &spec, const std::string &target, auto &&arguments) {
    if (!spec.method_is_template || !spec.returns_value || spec.returns_async)
        return;

    append_format(helper,
                  "{}static_assert(::gentest::detail::safe_sync_result<decltype({}({}))>, "
                  "\"gentest cannot discard an awaitable. Declare async tests with a gentest::awaitable<T> return type.\");\n",
                  spec.is_death ? "        " : "    ", target, std::forward<decltype(arguments)>(arguments));
}

std::string death_helper_body(const WrapperSpec &spec, const WrapperCall &call) {
    const auto            &formals     = spec.death_parameters;
    const std::string_view result_type = spec.returns_async ? "::gentest::awaitable<void>" : "void";
    const std::string_view await       = spec.returns_async ? "co_await " : "";
    std::string            helper;
    // Preserve declaration-bound spellings while preprocessing the formals.
    // Restore the consumer macros before emitting any authored row expressions.
    for (const auto &name : formals.bound_identifiers)
        append_format(helper, "#pragma push_macro(\"{}\")\n#undef {}\n", name, name);
    append_format(helper, "    auto gentest_invoke = [&]{}({}) -> {} {{\n", formals.template_parameters, formals.declarations, result_type);

    std::vector<std::string> types;
    std::vector<std::string> forwarded;
    for (std::size_t index = 0; index < formals.parameter_packs.size(); ++index) {
        const auto arg       = fmt::format("gentest_arg_{}", index);
        const auto expansion = formals.parameter_packs[index] ? "..." : "";
        types.push_back(fmt::format("decltype({}){}", arg, expansion));
        forwarded.push_back(forward_param_expr(arg) + expansion);
    }
    if (!types.empty()) {
        append_format(helper,
                      "        static_assert(::gentest::detail::safe_death_parameters<{}>, "
                      "\"death test parameters with nontrivial move, copy or destruction must be passed by reference\");\n",
                      fmt::join(types, ", "));
    }

    append_sync_result_check(helper, spec, call.target, fmt::join(forwarded, ", "));

    // Close the marker before the end of the full expression destroys the
    // returned value or coroutine frame. The guard also covers unwinding.
    helper += "        ::gentest::detail::CaseBodyScope gentest_body_scope;\n";
    append_format(helper, "        static_cast<void>({}{}({})), gentest_body_scope.finish();\n", await, call.target,
                  fmt::join(forwarded, ", "));
    helper += "    };\n";
    for (const auto &name : formals.bound_identifiers)
        append_format(helper, "#pragma pop_macro(\"{}\")\n", name);
    const auto op = formals.template_parameters.empty() || spec.template_args.empty()
                        ? ""
                        : fmt::format(".template operator()<{}>", fmt::join(spec.template_args, ", "));
    append_format(helper, "    {}gentest_invoke{}({});\n", await, op, call.arguments);
    return helper;
}

std::string build_helper_definition(const WrapperSpec &spec, std::string_view helper_name) {
    const bool include_self  = spec.kind == WrapperKind::MemberEphemeral || spec.kind == WrapperKind::MemberShared ||
                               spec.kind == WrapperKind::MemberEphemeralWithFixtures || spec.kind == WrapperKind::MemberSharedWithFixtures;
    const std::string params = build_helper_param_decls(spec.fixtures, include_self);

    // Keep the selected declaration and the arguments in their declared slots.
    const auto  qualified = qualify_global_callee(spec.callee) + (include_self ? "::" + spec.method : "");
    WrapperCall call{.target    = qualified,
                     .arguments = spec.fixtures.empty() ? spec.value_args : build_helper_bound_arg_list(spec.free_args)};
    if (!spec.overload_pointer_type.empty()) {
        call.target = fmt::format("static_cast<{}>(&{})", spec.overload_pointer_type, qualified);
        if (spec.overload_needs_object) {
            call.target = fmt::format("({}.*{})", forward_param_expr("gentest_self"), call.target);
        }
    } else if (!spec.death_parameters.template_target.empty()) {
        const auto &target = spec.death_parameters.template_target;
        call.target        = include_self ? fmt::format("{}.template {}", forward_param_expr("gentest_self"), target) : target;
    } else if (include_self) {
        call.target = fmt::format("{}.{}{}", forward_param_expr("gentest_self"), spec.method_is_template ? "template " : "", spec.method);
    }

    std::string            helper;
    const std::string_view result_type = spec.returns_async ? "::gentest::awaitable<void>" : "decltype(auto)";
    append_format(helper, "static {} {}({}) {{\n", result_type, helper_name, params);

    // Other declaring headers can contribute names to the registration TU.
    // Require the direct non-template target to remain unambiguous there.
    if (!spec.method_is_template && spec.overload_pointer_type.empty()) {
        append_format_runtime(helper, "    static_assert(requires {{ &{}; }});\n", qualified);
    }

    if (!spec.is_death)
        append_sync_result_check(helper, spec, call.target, call.arguments);

    if (spec.is_death) {
        helper += death_helper_body(spec, call);
    } else if (spec.returns_async) {
        // Keep argument temporaries (including defaults) alive across suspension
        // by awaiting the case in the same full expression that creates them.
        append_format(helper, "    static_cast<void>(co_await {}({}));\n", call.target, call.arguments);
    } else {
        append_format(helper, "    return {}({});\n", call.target, call.arguments);
    }
    helper += "}\n\n";
    return wrap_in_namespaces(spec, helper);
}

static std::string make_invoke_for_free(const std::string &fn, const std::string &args) {
    // Discard the result in place. Binding it to a local ("const auto x = f();")
    // copies a reference return: that does not compile for non-copyable or
    // abstract types, and for a bench it deep-copies inside the timed loop.
    return fmt::format("static_cast<void>({}{});", fn, args);
}

static void append_wrapper(std::string &out, const WrapperSpec &spec, const WrapperTemplates &templates) {
    if (spec.returns_async) {
        out += "static void " + spec.wrapper_name + "(void* ctx_) {\n";
        out += "    (void)ctx_;\n";
        out += "#if GENTEST_EXCEPTIONS_ENABLED\n";
        out += "    throw ::gentest::failure(\"async test invoked through synchronous Case::fn; use Case::async_fn\");\n";
        out += "#else\n";
        out += "    std::abort();\n";
        out += "#endif\n";
        out += "}\n\n";
        return;
    }

    switch (spec.kind) {
    case WrapperKind::Free: {
        if (!spec.is_death && !spec.is_measured && !spec.method_is_template && spec.value_args.empty() &&
            spec.overload_pointer_type.empty()) {
            const auto invoke = make_invoke_for_free(qualify_global_callee(spec.callee), format_call_args(spec.value_args));
            append_format_runtime(out, templates.free_test, fmt::arg("w", spec.wrapper_name), fmt::arg("invoke", invoke));
            return;
        }
        const auto helper_name      = helper_name_for(spec);
        const auto qualified_helper = qualify_global_name(spec.namespace_parts, helper_name);
        out += build_helper_definition(spec, helper_name);
        const auto invoke = make_invoke_for_free(qualified_helper, "()");
        append_format_runtime(out, spec.is_measured ? templates.free : templates.free_test, fmt::arg("w", spec.wrapper_name),
                              fmt::arg("invoke", invoke));
        // The runner selects the timed entrypoint once per epoch; fixture-free
        // calls need no phase lookup inside each iteration.
        if (spec.is_measured) {
            append_format_runtime(out, templates.free_test, fmt::arg("w", spec.wrapper_name + "_measured"), fmt::arg("invoke", invoke));
        }
        return;
    }
    case WrapperKind::FreeWithFixtures: {
        const auto helper_name      = helper_name_for(spec);
        const auto qualified_helper = qualify_global_name(spec.namespace_parts, helper_name);
        out += build_helper_definition(spec, helper_name);
        const std::string decls            = build_fixture_decls(spec.fixtures);
        const std::string inits            = build_fixture_inits(spec.fixtures);
        const std::string setup_flags      = build_fixture_setup_flags(spec.fixtures);
        const std::string setup_tracked    = build_fixture_setup_tracked(spec.fixtures);
        const std::string teardown_guarded = build_fixture_teardown_guarded(spec.fixtures);
        const auto        invoke = make_invoke_for_free(qualified_helper, format_call_args(build_helper_fixture_call_list(spec.fixtures)));
        if (!spec.is_measured) {
            append_format_runtime(out, templates.free_fixtures, fmt::arg("w", spec.wrapper_name), fmt::arg("decls", decls),
                                  fmt::arg("inits", inits), fmt::arg("setup_flags", setup_flags), fmt::arg("setup", setup_tracked),
                                  fmt::arg("teardown", teardown_guarded), fmt::arg("invoke", invoke));
            return;
        }

        const std::string bench_decls       = build_fixture_state_decls(spec.fixtures);
        const std::string bench_setup_flags = build_fixture_state_setup_flags(spec.fixtures);
        const std::string bench_inits       = build_fixture_bench_inits(spec.fixtures);
        const std::string bench_setup       = build_fixture_setup_tracked(spec.fixtures, "bench_state.", "bench_state.");
        const std::string bench_teardown    = build_fixture_teardown_guarded(spec.fixtures, "bench_state.");
        const auto        bench_invoke =
            make_invoke_for_free(qualified_helper, format_call_args(build_helper_fixture_call_list(spec.fixtures, "bench_state.")));
        append_format_runtime(out, templates.free_fixtures_measured, fmt::arg("w", spec.wrapper_name), fmt::arg("decls", decls),
                              fmt::arg("inits", inits), fmt::arg("setup_flags", setup_flags), fmt::arg("setup", setup_tracked),
                              fmt::arg("teardown", teardown_guarded), fmt::arg("invoke", invoke), fmt::arg("bench_decls", bench_decls),
                              fmt::arg("bench_setup_flags", bench_setup_flags), fmt::arg("bench_inits", bench_inits),
                              fmt::arg("bench_setup", bench_setup), fmt::arg("bench_teardown", bench_teardown),
                              fmt::arg("bench_invoke", bench_invoke));

        const auto measured_invoke = "auto& bench_state = " + spec.wrapper_name +
                                     "_bench_state();\n"
                                     "    if (!bench_state.ready) return;\n    " +
                                     bench_invoke;
        append_format_runtime(out, templates.free_test, fmt::arg("w", spec.wrapper_name + "_measured"),
                              fmt::arg("invoke", measured_invoke));
        return;
    }
    case WrapperKind::MemberEphemeral: {
        const auto helper_name      = helper_name_for(spec);
        const auto qualified_helper = qualify_global_name(spec.namespace_parts, helper_name);
        out += build_helper_definition(spec, helper_name);
        const auto invoke       = make_invoke_for_free(qualified_helper, "(fx_.ref())");
        const auto bench_invoke = make_invoke_for_free(qualified_helper, "(bench_state.fx_.ref())");
        append_format_runtime(out, templates.ephemeral, fmt::arg("w", spec.wrapper_name), fmt::arg("fixture", spec.callee),
                              fmt::arg("invoke", invoke), fmt::arg("bench_invoke", bench_invoke));
        return;
    }
    case WrapperKind::MemberShared: {
        const auto helper_name      = helper_name_for(spec);
        const auto qualified_helper = qualify_global_name(spec.namespace_parts, helper_name);
        out += build_helper_definition(spec, helper_name);
        const auto invoke = make_invoke_for_free(qualified_helper, "(*fx_)");
        append_format_runtime(out, templates.stateful, fmt::arg("w", spec.wrapper_name), fmt::arg("fixture", spec.callee),
                              fmt::arg("invoke", invoke));
        return;
    }
    case WrapperKind::MemberEphemeralWithFixtures: {
        const auto helper_name      = helper_name_for(spec);
        const auto qualified_helper = qualify_global_name(spec.namespace_parts, helper_name);
        out += build_helper_definition(spec, helper_name);
        const std::string decls            = build_fixture_decls(spec.fixtures);
        const std::string inits            = build_fixture_inits(spec.fixtures);
        const std::string setup_flags      = build_fixture_setup_flags(spec.fixtures);
        const std::string setup_tracked    = build_fixture_setup_tracked(spec.fixtures);
        const std::string teardown_guarded = build_fixture_teardown_guarded(spec.fixtures);
        const auto        invoke           = make_invoke_for_free(
            qualified_helper, format_call_args(prepend_call_arg("fx_.ref()", build_helper_fixture_call_list(spec.fixtures))));

        const std::string bench_decls       = build_fixture_state_decls(spec.fixtures);
        const std::string bench_setup_flags = build_fixture_state_setup_flags(spec.fixtures);
        const std::string bench_inits       = build_fixture_bench_inits(spec.fixtures);
        const std::string bench_setup       = build_fixture_setup_tracked(spec.fixtures, "bench_state.", "bench_state.");
        const std::string bench_teardown    = build_fixture_teardown_guarded(spec.fixtures, "bench_state.");
        const auto        bench_invoke      = make_invoke_for_free(
            qualified_helper,
            format_call_args(prepend_call_arg("bench_state.fx_.ref()", build_helper_fixture_call_list(spec.fixtures, "bench_state."))));

        out += "static void " + spec.wrapper_name + "(void* ctx_) {\n";
        out += "    (void)ctx_;\n";
        out += "    const auto phase = ::gentest::detail::bench_phase();\n";
        out += "    if (phase != ::gentest::detail::BenchPhase::None) {\n";
        out += "        struct BenchState {\n";
        out += "            ::gentest::detail::FixtureHandle<" + spec.callee + "> fx_{::gentest::detail::FixtureHandle<" + spec.callee +
               ">::empty()};\n";
        out += bench_decls;
        out += "            bool fx_teardown_armed = false;\n";
        out += bench_setup_flags;
        out += "            bool ready = false;\n";
        out += "        };\n";
        out += "        static thread_local BenchState bench_state{};\n";
        out += "        if (phase == ::gentest::detail::BenchPhase::Setup) {\n";
        out += "            bench_state = BenchState{};\n";
        out += "            if (!gentest_init_fixture(bench_state.fx_, \"" + escape_string(spec.callee) + "\")) return;\n";
        out += "            bench_state.fx_teardown_armed = true;\n";
        out += "            gentest_maybe_setup(bench_state.fx_.ref());\n";
        out += bench_inits;
        out += bench_setup;
        out += "            bench_state.ready = true;\n";
        out += "            return;\n";
        out += "        }\n";
        out += "        if (phase == ::gentest::detail::BenchPhase::Teardown) {\n";
        out += "            gentest_local_cleanup cleanup;\n";
        out += bench_teardown;
        out += "            if (bench_state.fx_teardown_armed) cleanup.run(bench_state.fx_.ref());\n";
        out += "            bench_state = BenchState{};\n";
        out += "            cleanup.rethrow_pending();\n";
        out += "            return;\n";
        out += "        }\n";
        out += "        if (phase == ::gentest::detail::BenchPhase::Call) {\n";
        out += "            if (!bench_state.ready) return;\n";
        out += "            " + bench_invoke + "\n";
        out += "            return;\n";
        out += "        }\n";
        out += "        return;\n";
        out += "    }\n";
        out += "    auto fx_ = ::gentest::detail::FixtureHandle<" + spec.callee + ">::empty();\n";
        out += "    if (!gentest_init_fixture(fx_, \"" + escape_string(spec.callee) + "\")) return;\n";
        out += "    bool fx_teardown_armed = false;\n";
        out += decls;
        out += inits;
        out += setup_flags;
        out += "    gentest_run_with_local_teardown(\n";
        out += "        [&] {\n";
        out += "            fx_teardown_armed = true;\n";
        out += "            gentest_maybe_setup(fx_.ref());\n";
        out += setup_tracked;
        out += "            " + invoke + "\n";
        out += "        },\n";
        out += "        [&]([[maybe_unused]] gentest_local_cleanup &cleanup) {\n";
        out += teardown_guarded;
        out += "            if (fx_teardown_armed) cleanup.run(fx_.ref());\n";
        out += "        });\n";
        out += "}\n\n";
        return;
    }
    case WrapperKind::MemberSharedWithFixtures: {
        const auto helper_name      = helper_name_for(spec);
        const auto qualified_helper = qualify_global_name(spec.namespace_parts, helper_name);
        out += build_helper_definition(spec, helper_name);
        const std::string decls            = build_fixture_decls(spec.fixtures);
        const std::string inits            = build_fixture_inits(spec.fixtures);
        const std::string setup_flags      = build_fixture_setup_flags(spec.fixtures);
        const std::string setup_tracked    = build_fixture_setup_tracked(spec.fixtures);
        const std::string teardown_guarded = build_fixture_teardown_guarded(spec.fixtures);
        const auto invoke = make_invoke_for_free(qualified_helper,
                                                 format_call_args(prepend_call_arg("*fx_", build_helper_fixture_call_list(spec.fixtures))));

        const std::string bench_decls       = build_fixture_state_decls(spec.fixtures);
        const std::string bench_setup_flags = build_fixture_state_setup_flags(spec.fixtures);
        const std::string bench_inits       = build_fixture_bench_inits(spec.fixtures);
        const std::string bench_setup       = build_fixture_setup_tracked(spec.fixtures, "bench_state.", "bench_state.");
        const std::string bench_teardown    = build_fixture_teardown_guarded(spec.fixtures, "bench_state.");
        const auto        bench_invoke      = make_invoke_for_free(
            qualified_helper, format_call_args(prepend_call_arg("*fx_", build_helper_fixture_call_list(spec.fixtures, "bench_state."))));

        out += "static void " + spec.wrapper_name + "(void* ctx_) {\n";
        out += "    auto* fx_ = static_cast<" + spec.callee + "*>(ctx_);\n";
        out += "    if (!fx_) {\n";
        out += "        gentest_record_fixture_failure(\"" + escape_string(spec.callee) + "\", \"instance missing\");\n";
        out += "        return;\n";
        out += "    }\n";
        out += "    const auto phase = ::gentest::detail::bench_phase();\n";
        out += "    if (phase != ::gentest::detail::BenchPhase::None) {\n";
        out += "        struct BenchState {\n";
        out += bench_decls;
        out += bench_setup_flags;
        out += "            bool ready = false;\n";
        out += "        };\n";
        out += "        static thread_local BenchState bench_state{};\n";
        out += "        if (phase == ::gentest::detail::BenchPhase::Setup) {\n";
        out += "            bench_state = BenchState{};\n";
        out += bench_inits;
        out += bench_setup;
        out += "            bench_state.ready = true;\n";
        out += "            return;\n";
        out += "        }\n";
        out += "        if (phase == ::gentest::detail::BenchPhase::Teardown) {\n";
        out += "            gentest_local_cleanup cleanup;\n";
        out += bench_teardown;
        out += "            bench_state = BenchState{};\n";
        out += "            cleanup.rethrow_pending();\n";
        out += "            return;\n";
        out += "        }\n";
        out += "        if (phase == ::gentest::detail::BenchPhase::Call) {\n";
        out += "            if (!bench_state.ready) return;\n";
        out += "            " + bench_invoke + "\n";
        out += "            return;\n";
        out += "        }\n";
        out += "        return;\n";
        out += "    }\n";
        out += decls;
        out += inits;
        out += setup_flags;
        out += "    gentest_run_with_local_teardown(\n";
        out += "        [&] {\n";
        out += setup_tracked;
        out += "            " + invoke + "\n";
        out += "        },\n";
        out += "        [&]([[maybe_unused]] gentest_local_cleanup &cleanup) {\n";
        out += teardown_guarded;
        out += "        });\n";
        out += "}\n\n";
        return;
    }
    }
}

std::string make_async_await_expr(const std::string &fn, const std::string &args) { return fmt::format("co_await {}{};", fn, args); }

void append_async_local_teardown_call(std::string &body, const std::string &body_code, std::size_t fixture_count) {
    append_format(body, "    co_await gentest_run_async_with_local_teardown<{}>([&](auto &guard) -> ::gentest::awaitable<void> {{\n",
                  fixture_count);
    body += body_code;
    body += "            co_return;\n";
    body += "        });\n";
}

void append_async_entrypoint(std::string &out, const WrapperSpec &spec, const std::string &body) {
    const std::string suffix       = spec.wrapper_name.substr(std::string_view("kCaseInvoke_").size());
    const std::string body_name    = "kCaseAsyncBody_" + suffix;
    const std::string wrapper_name = "kCaseAsyncInvoke_" + suffix;

    out += "static ::gentest::awaitable<void> " + body_name + "(void* ctx_) {\n";
    out += body;
    out += "}\n\n";
    out += "static ::gentest::detail::AsyncTaskPtr " + wrapper_name + "(void* ctx_) {\n";
    out += "    return ::gentest::detail::make_async_task(" + body_name + "(ctx_));\n";
    out += "}\n\n";
}

void append_async_wrapper(std::string &out, const WrapperSpec &spec) {
    if (!spec.returns_async) {
        return;
    }

    const auto helper_name      = async_helper_name_for(spec);
    const auto qualified_helper = qualify_global_name(spec.namespace_parts, helper_name);
    out += build_helper_definition(spec, helper_name);

    std::string body;
    switch (spec.kind) {
    case WrapperKind::Free: {
        body += "    (void)ctx_;\n";
        body += "    " + make_async_await_expr(qualified_helper, "()") + "\n";
        append_async_entrypoint(out, spec, body);
        return;
    }
    case WrapperKind::FreeWithFixtures: {
        const std::string decls         = build_fixture_decls(spec.fixtures);
        const std::string inits         = build_fixture_async_inits(spec.fixtures);
        const std::string setup_tracked = build_fixture_async_setup_tracked(spec.fixtures);
        const auto        invoke = make_async_await_expr(qualified_helper, format_call_args(build_helper_fixture_call_list(spec.fixtures)));
        body += "    (void)ctx_;\n";
        body += decls;
        body += inits;
        if (has_local_fixture(spec.fixtures)) {
            std::string async_body;
            async_body += setup_tracked;
            async_body += "            " + invoke + "\n";
            append_async_local_teardown_call(body, async_body, spec.fixtures.size());
        } else {
            body += "    " + invoke + "\n";
        }
        append_async_entrypoint(out, spec, body);
        return;
    }
    case WrapperKind::MemberEphemeral: {
        const auto invoke = make_async_await_expr(qualified_helper, "(fx_.ref())");
        body += "    (void)ctx_;\n";
        body += "    auto fx_ = ::gentest::detail::FixtureHandle<" + spec.callee + ">::empty();\n";
        body += "    if (!gentest_init_fixture(fx_, \"" + escape_string(spec.callee) + "\")) co_return;\n";
        std::string async_body;
        async_body += "            guard.arm(fx_.ref());\n";
        async_body += "            co_await gentest_maybe_async_setup(fx_.ref());\n";
        async_body += "            " + invoke + "\n";
        append_async_local_teardown_call(body, async_body, 1);
        append_async_entrypoint(out, spec, body);
        return;
    }
    case WrapperKind::MemberShared: {
        const auto invoke = make_async_await_expr(qualified_helper, "(*fx_)");
        body += "    auto* fx_ = static_cast<" + spec.callee + "*>(ctx_);\n";
        body += "    if (!fx_) {\n";
        body += "        gentest_record_fixture_failure(\"" + escape_string(spec.callee) + "\", \"instance missing\");\n";
        body += "        co_return;\n";
        body += "    }\n";
        body += "    " + invoke + "\n";
        append_async_entrypoint(out, spec, body);
        return;
    }
    case WrapperKind::MemberEphemeralWithFixtures: {
        const std::string decls         = build_fixture_decls(spec.fixtures);
        const std::string inits         = build_fixture_async_inits(spec.fixtures);
        const std::string setup_tracked = build_fixture_async_setup_tracked(spec.fixtures);
        const auto        invoke        = make_async_await_expr(
            qualified_helper, format_call_args(prepend_call_arg("fx_.ref()", build_helper_fixture_call_list(spec.fixtures))));
        body += "    (void)ctx_;\n";
        body += "    auto fx_ = ::gentest::detail::FixtureHandle<" + spec.callee + ">::empty();\n";
        body += "    if (!gentest_init_fixture(fx_, \"" + escape_string(spec.callee) + "\")) co_return;\n";
        body += decls;
        body += inits;
        std::string async_body;
        async_body += "            guard.arm(fx_.ref());\n";
        async_body += "            co_await gentest_maybe_async_setup(fx_.ref());\n";
        async_body += setup_tracked;
        async_body += "            " + invoke + "\n";
        append_async_local_teardown_call(body, async_body, spec.fixtures.size() + 1);
        append_async_entrypoint(out, spec, body);
        return;
    }
    case WrapperKind::MemberSharedWithFixtures: {
        const std::string decls         = build_fixture_decls(spec.fixtures);
        const std::string inits         = build_fixture_async_inits(spec.fixtures);
        const std::string setup_tracked = build_fixture_async_setup_tracked(spec.fixtures);
        const auto        invoke        = make_async_await_expr(
            qualified_helper, format_call_args(prepend_call_arg("*fx_", build_helper_fixture_call_list(spec.fixtures))));
        body += "    auto* fx_ = static_cast<" + spec.callee + "*>(ctx_);\n";
        body += "    if (!fx_) {\n";
        body += "        gentest_record_fixture_failure(\"" + escape_string(spec.callee) + "\", \"instance missing\");\n";
        body += "        co_return;\n";
        body += "    }\n";
        body += decls;
        body += inits;
        if (has_local_fixture(spec.fixtures)) {
            std::string async_body;
            async_body += setup_tracked;
            async_body += "            " + invoke + "\n";
            append_async_local_teardown_call(body, async_body, spec.fixtures.size());
        } else {
            body += "    " + invoke + "\n";
        }
        append_async_entrypoint(out, spec, body);
        return;
    }
    }
}

WrapperSpec build_wrapper_spec(const TestCaseInfo &test, std::size_t idx) {
    WrapperSpec spec{};
    spec.wrapper_name             = std::string("kCaseInvoke_") + std::to_string(idx);
    spec.value_args               = test.call_arguments; // may be empty
    spec.namespace_parts          = test.namespace_parts;
    spec.inline_namespace_indices = test.inline_namespace_indices;
    spec.overload_pointer_type    = test.overload_pointer_type;
    spec.overload_needs_object    = test.overload_needs_object;
    spec.method_is_template       = test.is_function_template;
    spec.is_measured              = test.is_benchmark || test.is_jitter;
    spec.death_parameters         = test.death_parameters;
    spec.template_args            = test.template_args;
    if (test.fixture_qualified_name.empty()) {
        if (!test.free_fixtures.empty()) {
            spec.kind      = WrapperKind::FreeWithFixtures;
            spec.callee    = test.qualified_name;
            spec.fixtures  = test.free_fixtures;
            spec.free_args = test.free_call_args;
        } else {
            spec.kind   = WrapperKind::Free;
            spec.callee = test.qualified_name;
        }
    } else {
        const bool has_extra_fixtures = !test.free_fixtures.empty();
        switch (test.fixture_lifetime) {
        case FixtureLifetime::MemberSuite:
        case FixtureLifetime::MemberGlobal:
            spec.kind = has_extra_fixtures ? WrapperKind::MemberSharedWithFixtures : WrapperKind::MemberShared;
            break;
        case FixtureLifetime::MemberEphemeral:
        case FixtureLifetime::None:
        default: spec.kind = has_extra_fixtures ? WrapperKind::MemberEphemeralWithFixtures : WrapperKind::MemberEphemeral; break;
        }
        spec.callee    = test.fixture_qualified_name;
        spec.method    = extract_method_name(test.qualified_name);
        spec.fixtures  = test.free_fixtures;
        spec.free_args = test.free_call_args;
    }
    spec.returns_value = test.returns_value;
    spec.returns_async = test.returns_async;
    spec.is_death      = test.is_death;
    return spec;
}
} // namespace

std::string render_wrappers(const std::vector<TestCaseInfo> &cases, const WrapperTemplates &templates) {
    std::string out;
    out.reserve(cases.size() * 160);
    for (std::size_t idx = 0; idx < cases.size(); ++idx) {
        const auto &test = cases[idx];
        const auto  spec = build_wrapper_spec(test, idx);
        append_wrapper(out, spec, templates);
        append_async_wrapper(out, spec);
    }
    return out;
}

std::string render_case_entries(const std::vector<TestCaseInfo> &cases, const std::vector<std::string> &tag_names,
                                const std::vector<std::string> &req_names, const std::string &tpl_case_entry, std::size_t first,
                                std::size_t last) {
    last = std::min(last, cases.size());
    std::string out;
    out.reserve((last - first) * 160);
    for (std::size_t idx = first; idx < last; ++idx) {
        const auto &test             = cases[idx];
        const auto  grouping_fixture = case_grouping_fixture(test);
        const auto &fixture_name     = grouping_fixture.first;
        const auto  fixture_lifetime = grouping_fixture.second;
        const bool  has_measured_entrypoint =
            (test.is_benchmark || test.is_jitter) && !test.returns_async && test.fixture_qualified_name.empty();
        append_format_runtime(
            out, tpl_case_entry, fmt::arg("name", escape_string(test.display_name, true)),
            fmt::arg("wrapper", std::string("::kCaseInvoke_") + std::to_string(idx)), fmt::arg("file", escape_string(test.filename)),
            fmt::arg("line", test.line), fmt::arg("is_bench", test.is_benchmark ? "true" : "false"),
            fmt::arg("is_jitter", test.is_jitter ? "true" : "false"), fmt::arg("is_baseline", test.is_baseline ? "true" : "false"),
            fmt::arg("tags", tag_names[idx]), fmt::arg("reqs", req_names[idx]),
            fmt::arg("skip_reason", !test.skip_reason.empty() ? "\"" + escape_string(test.skip_reason) + "\"" : std::string("{}")),
            fmt::arg("should_skip", test.should_skip ? "true" : "false"),
            fmt::arg("fixture", !fixture_name.empty() ? "\"" + escape_string(fixture_name) + "\"" : std::string("{}")),
            fmt::arg("lifetime", fixture_lifetime_literal(fixture_lifetime)),
            fmt::arg("suite", !test.suite_name.empty() ? "\"" + escape_string(test.suite_name) + "\"" : std::string("{}")),
            fmt::arg("async_wrapper",
                     test.returns_async ? std::string("&::kCaseAsyncInvoke_") + std::to_string(idx) : std::string("nullptr")),
            fmt::arg("is_async", test.returns_async ? "true" : "false"), fmt::arg("is_death", test.is_death ? "true" : "false"),
            fmt::arg("items_per_call", fmt::format("{}ULL", test.items_per_call)),
            fmt::arg("owner", !test.owner.empty() ? "\"" + escape_string(test.owner) + "\"" : std::string("{}")),
            fmt::arg("benchmark_execution",
                     test.benchmark.once ? "gentest::BenchmarkExecution::Once" : "gentest::BenchmarkExecution::Calibrated"),
            fmt::arg("benchmark_time_source",
                     test.benchmark.supplied_time ? "gentest::BenchmarkTimeSource::Supplied" : "gentest::BenchmarkTimeSource::Runner"),
            fmt::arg("benchmark_warmup",
                     test.benchmark.warmup_epochs ? fmt::format("std::size_t{{{}ULL}}", *test.benchmark.warmup_epochs) : "{}"),
            fmt::arg("measured_wrapper", has_measured_entrypoint ? "&::kCaseInvoke_" + std::to_string(idx) + "_measured" : "nullptr"));
    }
    return out;
}

std::string render_fixture_registrations(const std::vector<FixtureDeclInfo> &fixtures) {
    std::string out;
    for (const auto &fx : fixtures) {
        if (fx.scope == FixtureScope::Local) {
            continue;
        }
        std::string type_name = fx.registration_type_name.empty() ? fx.qualified_name : fx.registration_type_name;
        if (!type_name.starts_with("::")) {
            type_name.insert(type_name.begin(), ':');
            type_name.insert(type_name.begin(), ':');
        }
        const char       *scope_literal = (fx.scope == FixtureScope::Suite) ? "::gentest::detail::SharedFixtureScope::Suite"
                                                                            : "::gentest::detail::SharedFixtureScope::Global";
        const std::string suite_literal =
            (fx.scope == FixtureScope::Suite) ? ("\"" + escape_string(fx.suite_name) + "\"") : std::string("{}");
        append_format(out, "        ::gentest::detail::register_shared_fixture<{}>({}, {}, \"{}\");\n", type_name, scope_literal,
                      suite_literal, escape_string(fx.qualified_name));
    }
    return out;
}

} // namespace gentest::codegen::render
