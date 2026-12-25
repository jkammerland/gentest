#include "render_mocks.hpp"

#include "mock_domain_plan.hpp"
#include "render.hpp"
#include "scan_utils.hpp"
#include "templates_mocks.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fmt/format.h>
#include <fstream>
#include <iterator>
#include <llvm/ADT/StringRef.h>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace {
class RenderBuffer {
  public:
    void reserve(std::size_t size) { buffer_.reserve(size); }

    void append_raw(std::string_view text) { buffer_.append(text.data(), text.data() + text.size()); }

    template <typename... Args> void append(fmt::format_string<Args...> format_string, Args &&...args) {
        fmt::format_to(std::back_inserter(buffer_), format_string, std::forward<Args>(args)...);
    }

    std::string str() const { return fmt::to_string(buffer_); }

  private:
    fmt::memory_buffer buffer_;
};
} // namespace

namespace gentest::codegen::render {
namespace {
using ::gentest::codegen::CollectorOptions;
using ::gentest::codegen::MockBackend;
using ::gentest::codegen::MockClassInfo;
using ::gentest::codegen::MockMethodCvQualifier;
using ::gentest::codegen::MockMethodDeclarationInfo;
using ::gentest::codegen::MockMethodInfo;
using ::gentest::codegen::MockMethodQualifiers;
using ::gentest::codegen::MockMethodRefQualifier;
using ::gentest::codegen::MockParamInfo;

std::string qualifiers_for(const MockMethodQualifiers &qualifiers) {
    std::string q;
    switch (qualifiers.cv) {
    case MockMethodCvQualifier::Const: q += " const"; break;
    case MockMethodCvQualifier::Volatile: q += " volatile"; break;
    case MockMethodCvQualifier::ConstVolatile: q += " const volatile"; break;
    case MockMethodCvQualifier::None: break;
    }
    switch (qualifiers.ref) {
    case MockMethodRefQualifier::LValue: q += " &"; break;
    case MockMethodRefQualifier::RValue: q += " &&"; break;
    case MockMethodRefQualifier::None: break;
    }
    if (qualifiers.is_noexcept)
        q += " noexcept";
    return q;
}

std::string cv_ref_qualifiers_for(const MockMethodQualifiers &qualifiers) {
    std::string q;
    switch (qualifiers.cv) {
    case MockMethodCvQualifier::Const: q += " const"; break;
    case MockMethodCvQualifier::Volatile: q += " volatile"; break;
    case MockMethodCvQualifier::ConstVolatile: q += " const volatile"; break;
    case MockMethodCvQualifier::None: break;
    }
    switch (qualifiers.ref) {
    case MockMethodRefQualifier::LValue: q += " &"; break;
    case MockMethodRefQualifier::RValue: q += " &&"; break;
    case MockMethodRefQualifier::None: break;
    }
    return q;
}

struct MethodTypeRenderParts {
    std::string return_type;
    std::string parameter_list;
    std::string parameter_list_with_defaults;
    std::string parameter_types;
    std::string qualifiers;
    std::string declarator;
    std::string declarator_with_defaults;
    std::string signature;
    std::string expectation_push_types;
    std::string pointer_type;
};

// Forward declarations
std::string           argument_list(const MockMethodInfo &method);
std::string           generate_dispatcher_header(const std::filesystem::path &included_file);
MethodTypeRenderParts render_method_type_parts(const MockClassInfo &cls, const MockMethodInfo &method);
std::size_t           first_trailing_default_arg(const MockMethodInfo &method);
std::string join_rendered_parameter_list(const std::vector<MockParamInfo> &params, bool include_names, bool include_defaults = false);

std::string_view trim_ascii(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) {
        text.remove_suffix(1);
    }
    return text;
}

std::vector<std::string_view> split_top_level_commas(std::string_view text) {
    std::vector<std::string_view> parts;
    std::size_t                   start  = 0;
    int                           angles = 0;
    int                           parens = 0;
    int                           braces = 0;
    int                           square = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        switch (text[i]) {
        case '<': ++angles; break;
        case '>':
            if (angles > 0) {
                --angles;
            }
            break;
        case '(': ++parens; break;
        case ')':
            if (parens > 0) {
                --parens;
            }
            break;
        case '{': ++braces; break;
        case '}':
            if (braces > 0) {
                --braces;
            }
            break;
        case '[': ++square; break;
        case ']':
            if (square > 0) {
                --square;
            }
            break;
        case ',':
            if (angles == 0 && parens == 0 && braces == 0 && square == 0) {
                parts.push_back(trim_ascii(text.substr(start, i - start)));
                start = i + 1;
            }
            break;
        default: break;
        }
    }
    parts.push_back(trim_ascii(text.substr(start)));
    return parts;
}

std::string strip_default_template_argument(std::string_view clause) {
    int angles = 0;
    int parens = 0;
    int braces = 0;
    int square = 0;
    for (std::size_t i = 0; i < clause.size(); ++i) {
        switch (clause[i]) {
        case '<': ++angles; break;
        case '>':
            if (angles > 0) {
                --angles;
            }
            break;
        case '(': ++parens; break;
        case ')':
            if (parens > 0) {
                --parens;
            }
            break;
        case '{': ++braces; break;
        case '}':
            if (braces > 0) {
                --braces;
            }
            break;
        case '[': ++square; break;
        case ']':
            if (square > 0) {
                --square;
            }
            break;
        case '=':
            if (angles == 0 && parens == 0 && braces == 0 && square == 0) {
                return std::string(trim_ascii(clause.substr(0, i)));
            }
            break;
        default: break;
        }
    }
    return std::string(trim_ascii(clause));
}

std::string template_prefix_without_defaults(std::string_view prefix) {
    const std::size_t open  = prefix.find('<');
    const std::size_t close = prefix.rfind('>');
    if (open == std::string::npos || close == std::string::npos || close <= open) {
        return std::string(prefix);
    }

    const std::string_view clause_text(prefix.data() + open + 1, close - open - 1);
    const auto             clauses = split_top_level_commas(clause_text);

    std::string out(prefix.substr(0, open + 1));
    for (std::size_t i = 0; i < clauses.size(); ++i) {
        if (i != 0) {
            out += ", ";
        }
        out += strip_default_template_argument(clauses[i]);
    }
    out += std::string(prefix.substr(close));
    return out;
}

bool contains_identifier_token(std::string_view text, std::string_view token) {
    if (token.empty()) {
        return false;
    }
    std::size_t pos = 0;
    while ((pos = text.find(token, pos)) != std::string_view::npos) {
        const bool        left_ok  = pos == 0 || !(std::isalnum(static_cast<unsigned char>(text[pos - 1])) || text[pos - 1] == '_');
        const std::size_t end      = pos + token.size();
        const bool        right_ok = end >= text.size() || !(std::isalnum(static_cast<unsigned char>(text[end])) || text[end] == '_');
        if (left_ok && right_ok) {
            return true;
        }
        pos = end;
    }
    return false;
}

bool supports_runtime_template_method_ptr_match(const MockMethodInfo &method) {
    if (method.template_prefix.empty()) {
        return false;
    }
    const std::size_t open  = method.template_prefix.find('<');
    const std::size_t close = method.template_prefix.rfind('>');
    if (open == std::string::npos || close == std::string::npos || close <= open) {
        return false;
    }

    const std::string clause_text(method.template_prefix.substr(open + 1, close - open - 1));
    const auto        clauses = split_top_level_commas(clause_text);
    if (clauses.empty()) {
        return false;
    }

    for (const auto clause : clauses) {
        const auto trimmed = trim_ascii(clause);
        if (!(trimmed.starts_with("typename") || trimmed.starts_with("class"))) {
            return false;
        }
    }

    // A partial specialization cannot deduce a parameter from these types.
    const auto is_deduced_from = [](std::string_view type, std::string_view param) {
        return !type.starts_with("decltype(") && !type.starts_with("typename ") && contains_identifier_token(type, param);
    };
    for (const auto &param : method.template_params) {
        if (!is_deduced_from(method.return_type, param.name) &&
            std::ranges::none_of(method.parameters, [&](const MockParamInfo &arg) { return is_deduced_from(arg.type, param.name); })) {
            return false;
        }
    }
    return true;
}

bool pointer_type_depends_on_template_params(const MockMethodInfo &method, std::string_view pointer_type) {
    if (method.template_prefix.empty()) {
        return false;
    }

    for (const auto &param : method.template_params) {
        if (contains_identifier_token(pointer_type, param.name)) {
            return true;
        }
    }
    return false;
}

std::string template_usage_suffix(const MockMethodInfo &method) {
    if (method.template_params.empty()) {
        return {};
    }
    std::string out = "<";
    for (std::size_t i = 0; i < method.template_params.size(); ++i) {
        if (i != 0) {
            out += ", ";
        }
        out += method.template_params[i].usage_spelling;
    }
    out += '>';
    return out;
}

// `&Class::name<Args>`. An operator name must not run into the template
// argument list: `operator<<T>` would lex as `operator<<`.
std::string raw_method_reference(const MockMethodInfo &method, std::string_view class_name, const std::string &tpl_usage) {
    const bool separate = !tpl_usage.empty() && method.method_name.starts_with("operator");
    return fmt::format("&{0}::{1}{2}{3}", class_name, method.method_name, separate ? " " : "", tpl_usage);
}

// The declarations that a call to `method` reaches, the captured one first.
std::vector<MockMethodDeclarationInfo> declarations_of(const MockClassInfo &cls, const MockMethodInfo &method) {
    if (!method.declarations.empty()) {
        return method.declarations;
    }
    const bool declared_by_target = method.qualified_name == fmt::format("{}::{}", cls.qualified_name, method.method_name);
    return {MockMethodDeclarationInfo{
        .declaring_class = declared_by_target ? "::" + cls.qualified_name : std::string{},
        .return_type     = method.return_type,
        .is_protected    = method.is_protected,
        .is_noexcept     = method.qualifiers.is_noexcept,
    }};
}

bool is_declared_by_target(const MockClassInfo &cls, const MockMethodDeclarationInfo &declaration) {
    return declaration.declaring_class.empty() || declaration.declaring_class == "::" + cls.qualified_name;
}

// Constant expression that names exactly one declaration of `method`, usable as
// a template argument. `naming_class` is the class that the name is looked up
// in: the declaring class, whose members the target may hide, or a class
// derived from it that may access a protected member. The cast selects one
// overload, also from a set that contains member templates. The pointer keeps
// the type of its declaring class, because GCC rejects a base-to-derived
// conversion in a template argument.
std::string named_declaration(const MockMethodInfo &method, const MockMethodDeclarationInfo &declaration, std::string_view naming_class,
                              const std::string &tpl_usage) {
    const std::string    raw        = raw_method_reference(method, naming_class, tpl_usage);
    const std::string    parameters = join_rendered_parameter_list(method.parameters, false);
    MockMethodQualifiers qualifiers = method.qualifiers;
    qualifiers.is_noexcept          = declaration.is_noexcept;
    if (declaration.declaring_class.empty()) {
        return fmt::format("::gentest::detail::mocking::DeclaredMethod<{}({}){}>::select({})", declaration.return_type, parameters,
                           qualifiers_for(qualifiers), raw);
    }
    const std::string scope = method.is_static ? std::string{} : declaration.declaring_class + "::";
    return fmt::format("static_cast<{} ({}*)({}){}>({})", declaration.return_type, scope, parameters, qualifiers_for(qualifiers), raw);
}

// Class nested in the mock that selects a protected declaration. It derives
// from the class that declares the method, or from the target.
std::string protected_access_class(const MockClassInfo &cls, const MockMethodDeclarationInfo &declaration, std::size_t index,
                                   std::size_t declaration_index) {
    return is_declared_by_target(cls, declaration) ? "GentestProtected" : fmt::format("GentestInherited_{}_{}", index, declaration_index);
}

// A protected or private base hides a method that is public in its own class.
// Inside a class that derives from the target, MSVC then rejects the name even
// through the declaring class, so InheritedMethods names it outside the mock.
bool is_hidden_by_base_access(const MockMethodInfo &method, const MockMethodDeclarationInfo &declaration) {
    return method.is_protected && !declaration.is_protected && !declaration.declaring_class.empty();
}

// The pointer that a declaration of the mocked method is known by outside the
// mock.
std::string declaration_reference(const MockClassInfo &cls, std::size_t index, std::size_t declaration_index,
                                  const std::string &tpl_usage) {
    const auto       &method      = cls.methods[index];
    const std::string fq_type     = "::" + cls.qualified_name;
    const auto        declaration = declarations_of(cls, method)[declaration_index];
    if (declaration.is_protected) {
        return fmt::format("::gentest::mock<{}>::{}::gentest_method_{}{}", fq_type,
                           protected_access_class(cls, declaration, index, declaration_index), index, tpl_usage);
    }
    if (is_hidden_by_base_access(method, declaration)) {
        return fmt::format("::gentest::detail::mocking::InheritedMethods<{}>::method_{}_{}{}", fq_type, index, declaration_index,
                           tpl_usage);
    }
    return named_declaration(method, declaration, declaration.declaring_class.empty() ? fq_type : declaration.declaring_class, tpl_usage);
}

// The dispatch is a single expression: generated locals would collide with
// user parameter names such as `token`.
std::string dispatch_block(const std::string &indent, const MockClassInfo &cls, std::size_t index, const std::string &tpl_usage) {
    const auto       &method = cls.methods[index];
    RenderBuffer      block;
    const auto        type_parts        = render_method_type_parts(cls, method);
    const std::string args              = argument_list(method);
    const bool        returns_value     = method.return_type != "void";
    const std::string fq_method         = fmt::format("::{}", method.qualified_name);
    const std::string fq_method_escaped = escape_string(fq_method);
    const std::string dispatch_args     = args.empty() ? std::string{} : fmt::format(", {}", args);
    const std::string method_ref        = declaration_reference(cls, index, 0, tpl_usage);
    // The exception specification of a member template can depend on its
    // arguments. Without the cast the pointer has the type that callers name.
    const bool is_only_overload =
        std::ranges::count_if(cls.methods, [&](const auto &other) { return other.method_name == method.method_name; }) == 1;
    const std::string fallback_ref = !method.template_prefix.empty() && !method.is_protected && is_only_overload
                                         ? raw_method_reference(method, "::" + cls.qualified_name, tpl_usage)
                                         : method_ref;
    const auto        dispatch     = method.qualifiers.is_noexcept ? "dispatch_deferred" : "dispatch_with_fallback";
    block.append("{0}{1}this->gentest_mock_state_.template {3}<{2}>(\n", indent, returns_value ? "return " : "",
                 type_parts.expectation_push_types, dispatch);
    block.append("{0}    ::gentest::detail::mocking::method_constant_identity<{1}>(),\n", indent, method_ref);
    block.append("{0}    this->gentest_mock_state_.identify({1}),\n", indent, fallback_ref);
    block.append("{0}    \"{1}\"{2});\n", indent, fq_method_escaped, dispatch_args);
    return block.str();
}

std::string join_rendered_parameter_list(const std::vector<MockParamInfo> &params, bool include_names, bool include_defaults) {
    std::string out;
    out.reserve(params.size() * 16);
    for (std::size_t i = 0; i < params.size(); ++i) {
        if (i != 0)
            out += ", ";
        if (include_names && !params[i].declaration.empty()) {
            out += params[i].declaration;
        } else {
            out += params[i].type;
            if (include_names && !params[i].name.empty()) {
                out += ' ';
                out += params[i].name;
            }
        }
        if (include_names && include_defaults && !params[i].default_arg.empty()) {
            out += " = ";
            out += params[i].default_arg;
        }
    }
    return out;
}

MethodTypeRenderParts render_method_type_parts(const MockMethodInfo &method) {
    MethodTypeRenderParts parts;
    parts.return_type                  = method.return_type;
    parts.parameter_list               = join_rendered_parameter_list(method.parameters, true);
    parts.parameter_list_with_defaults = join_rendered_parameter_list(method.parameters, true, true);
    parts.parameter_types              = join_rendered_parameter_list(method.parameters, false);
    parts.qualifiers                   = qualifiers_for(method.qualifiers);
    parts.declarator                   = fmt::format("{}({}){}", method.method_name, parts.parameter_list, parts.qualifiers);
    parts.declarator_with_defaults     = fmt::format("{}({}){}", method.method_name, parts.parameter_list_with_defaults, parts.qualifiers);
    parts.signature                    = fmt::format("{}({})", parts.return_type, parts.parameter_types);
    parts.expectation_push_types       = parts.return_type;
    if (!parts.parameter_types.empty()) {
        parts.expectation_push_types += ", ";
        parts.expectation_push_types += parts.parameter_types;
    }
    return parts;
}

std::string join_parameter_list(const std::vector<MockParamInfo> &params) { return join_rendered_parameter_list(params, true); }

std::string join_parameter_list_with_defaults(const std::vector<MockParamInfo> &params) {
    return join_rendered_parameter_list(params, true, true);
}

MethodTypeRenderParts render_method_type_parts(const MockClassInfo &cls, const MockMethodInfo &method) {
    MethodTypeRenderParts parts = render_method_type_parts(method);
    if (method.is_static) {
        parts.pointer_type += parts.return_type;
        parts.pointer_type += " (*)(";
        parts.pointer_type += parts.parameter_types;
        parts.pointer_type += ')';
        parts.pointer_type += parts.qualifiers;
        return parts;
    }
    parts.pointer_type += parts.return_type;
    parts.pointer_type += " (";
    parts.pointer_type += "::";
    parts.pointer_type += cls.qualified_name;
    parts.pointer_type += "::*)(";
    parts.pointer_type += parts.parameter_types;
    parts.pointer_type += ')';
    parts.pointer_type += parts.qualifiers;
    return parts;
}

std::string render_method_declaration(std::string_view scope_prefix, const MethodTypeRenderParts &parts, bool include_defaults = false) {
    return fmt::format("{} {}{}", parts.return_type, scope_prefix, include_defaults ? parts.declarator_with_defaults : parts.declarator);
}

std::string split_namespace_and_type(const std::string &qualified, std::string &type_out) {
    auto pos = qualified.rfind("::");
    if (pos == std::string::npos) {
        type_out = qualified;
        return {};
    }
    type_out = qualified.substr(pos + 2);
    return qualified.substr(0, pos);
}

std::string open_namespaces(const std::string &ns) {
    std::string code;
    if (ns.empty())
        return code;
    std::size_t start = 0;
    while (true) {
        auto        pos  = ns.find("::", start);
        std::string part = pos == std::string::npos ? ns.substr(start) : ns.substr(start, pos - start);
        if (!part.empty())
            code += "namespace " + part + " {\n";
        if (pos == std::string::npos)
            break;
        start = pos + 2;
    }
    return code;
}

std::string close_namespaces(const std::string &ns) {
    std::string code;
    if (ns.empty())
        return code;
    std::size_t count = 0;
    std::size_t pos   = 0;
    while (true) {
        ++count;
        pos = ns.find("::", pos);
        if (pos == std::string::npos)
            break;
        pos += 2;
    }
    for (std::size_t i = 0; i < count; ++i)
        code += "}\n";
    return code;
}

std::string forward_original_declaration(const MockClassInfo &cls) {
    std::string       type_name;
    const std::string ns = split_namespace_and_type(cls.qualified_name, type_name);
    RenderBuffer      out;
    out.append_raw(open_namespaces(ns));
    out.append("struct {} {{\n", type_name);
    if (cls.has_virtual_destructor) {
        out.append("    virtual ~{}() {{}}\n", type_name);
    }
    for (const auto &m : cls.methods) {
        const auto type_parts = render_method_type_parts(m);
        if (!m.template_prefix.empty()) {
            out.append("    {}\n", m.template_prefix);
        }
        const char *virt = m.is_virtual ? "virtual " : "";
        out.append("    {}{};\n", virt, render_method_declaration({}, type_parts));
    }
    out.append_raw("};\n");
    out.append_raw(close_namespaces(ns));
    out.append_raw("\n");
    return out.str();
}

enum class ForwardingMode {
    Borrow,
    Copy,
    Forward,
    Move,
};

struct ForwardingPolicy {
    enum class ValuePassPolicy {
        Copy,
        Move,
    };

    // Default policy keeps current behavior (move from by-value params).
    static constexpr ValuePassPolicy value_pass_policy = ValuePassPolicy::Move;

    [[nodiscard]] ForwardingMode mode_for(const MockParamInfo &param) const {
        switch (param.pass_style) {
        case MockParamInfo::PassStyle::ForwardingRef: return ForwardingMode::Forward;
        case MockParamInfo::PassStyle::LValueRef: return ForwardingMode::Borrow;
        case MockParamInfo::PassStyle::RValueRef: return ForwardingMode::Move;
        case MockParamInfo::PassStyle::Value:
            return value_pass_policy == ValuePassPolicy::Copy ? ForwardingMode::Copy : ForwardingMode::Move;
        }
        return ForwardingMode::Move;
    }

    [[nodiscard]] std::string expr_for(const MockParamInfo &param) const {
        switch (mode_for(param)) {
        case ForwardingMode::Forward: {
            std::string out;
            out.reserve(param.name.size() * 2 + 24);
            out += "static_cast<decltype(";
            out += param.name;
            out += ")&&>(";
            out += param.name;
            out += ')';
            return out;
        }
        case ForwardingMode::Borrow:
        case ForwardingMode::Copy: return param.name;
        case ForwardingMode::Move: break;
        }
        std::string out;
        out.reserve(param.name.size() * 2 + 24);
        out += "static_cast<decltype(";
        out += param.name;
        out += ")&&>(";
        out += param.name;
        out += ')';
        return out;
    }
};

// A function parameter pack is spelled `Ts &&...` / `Ts...`.
bool is_parameter_pack(const MockParamInfo &param) { return std::string_view(param.type).ends_with("..."); }

std::string argument_expr(const MockParamInfo &param) {
    static const ForwardingPolicy policy{};
    std::string                   expr = policy.expr_for(param);
    if (is_parameter_pack(param)) {
        expr += "...";
    }
    return expr;
}

// Statement that marks a constructor parameter as used.
std::string unused_parameter_statement(const MockParamInfo &param) {
    return is_parameter_pack(param) ? fmt::format("((void){}, ...);", param.name) : fmt::format("(void){};", param.name);
}

std::string build_method_declaration(const MockClassInfo &cls, std::size_t index) {
    const auto  &method = cls.methods[index];
    RenderBuffer decl;
    const auto   type_parts = render_method_type_parts(method);
    if (!method.template_prefix.empty()) {
        decl.append("{}\n", method.template_prefix);
    }
    decl.append("{}", render_method_declaration({}, type_parts, true));
    if (cls.derive_for_virtual && method.is_virtual) {
        decl.append_raw(" override");
    }
    if (!method.template_prefix.empty()) {
        // Inline definition for template methods (must be visible to callers)
        const std::string tpl_use = template_usage_suffix(method);
        // The target decides which arguments it accepts. Only the mock itself
        // can call a protected template, so its constraints are left out.
        if (method.is_constrained && !method.is_protected) {
            decl.append(" requires requires {{ {}; }}", declaration_reference(cls, index, 0, tpl_use));
        }
        decl.append_raw(" {");
        decl.append_raw("\n");
        decl.append_raw(dispatch_block("        ", cls, index, tpl_use));
        decl.append_raw("    }");
    } else {
        decl.append_raw(";");
    }
    return decl.str();
}

std::string argument_list(const MockMethodInfo &method) {
    std::string args;
    for (std::size_t i = 0; i < method.parameters.size(); ++i) {
        if (i != 0)
            args += ", ";
        args += argument_expr(method.parameters[i]);
    }
    return args;
}

// A mock that does not derive from its target takes the arguments of the
// constructors that the target inherits, and ignores them. `condition` rejects
// other arguments.
std::string inherited_constructor_template(std::string_view mock_name, std::string_view condition) {
    return fmt::format("    template <class... GentestArgs>\n        requires {}\n    explicit {}(GentestArgs &&...) {{}}\n", condition,
                       mock_name);
}

std::string constructors_block(const MockClassInfo &cls) {
    RenderBuffer block;
    if (cls.has_accessible_default_ctor) {
        block.append_raw("    mock();\n");
    }
    if (cls.inherits_constructors && !cls.derive_for_virtual) {
        const auto condition =
            fmt::format("::gentest::detail::mocking::ConstructorArguments<::{}, mock, GentestArgs...>", cls.qualified_name);
        block.append_raw(inherited_constructor_template("mock", condition));
    }

    for (const auto &ctor : cls.constructors) {
        if (!ctor.template_prefix.empty()) {
            block.append("    {}\n", ctor.template_prefix);
        }
        if (ctor.is_explicit) {
            block.append_raw("    explicit mock(");
        } else {
            block.append_raw("    mock(");
        }
        block.append("{}", join_parameter_list_with_defaults(ctor.parameters));
        block.append_raw(")");
        if (ctor.is_noexcept) {
            block.append_raw(" noexcept");
        }
        block.append_raw(";\n");
    }

    block.append_raw("    ~mock()");
    if (cls.has_virtual_destructor && cls.derive_for_virtual) {
        block.append_raw(" override");
    }
    block.append_raw(";\n");
    return block.str();
}

std::string base_method_using_declarations(const std::string &fq_type, const std::vector<std::string> &method_names) {
    RenderBuffer block;
    for (const auto &name : method_names) {
        block.append("    using {}::{};\n", fq_type, name);
    }
    return block.str();
}

// Constructors that the target inherits, or that have a parameter type or a
// constraint that the mock cannot repeat. The declared constructors hide the
// others that this names.
std::string inherited_constructors_block(const MockClassInfo &cls, const std::string &fq_type) {
    return cls.inherits_constructors
               ? fmt::format("    using GentestConstructors = {};\n    using GentestConstructors::GentestConstructors;\n", fq_type)
               : std::string{};
}

std::string method_declarations_block(const MockClassInfo &cls) {
    RenderBuffer block;
    for (std::size_t index = 0; index < cls.methods.size(); ++index) {
        block.append_raw("    ");
        block.append_raw(build_method_declaration(cls, index));
        block.append_raw("\n");
    }
    return block.str();
}

std::string method_access_declarations(const MockClassInfo &cls, const std::string &fq_type) {
    // Name each original member through a derived type. A using-declaration
    // would import every overload, including inaccessible private siblings.
    RenderBuffer access;
    RenderBuffer own;
    RenderBuffer names;
    RenderBuffer operators;

    std::unordered_map<std::string, std::size_t> name_counts;
    for (const auto &method : cls.methods) {
        ++name_counts[method.method_name];
    }

    for (std::size_t i = 0; i < cls.methods.size(); ++i) {
        const auto &method       = cls.methods[i];
        const auto  declarations = declarations_of(cls, method);
        const auto  usage        = template_usage_suffix(method);
        for (std::size_t j = 0; j < declarations.size(); ++j) {
            if (!declarations[j].is_protected) {
                continue;
            }
            const auto helper = protected_access_class(cls, declarations[j], i, j);
            const auto ref    = named_declaration(method, declarations[j], helper, usage);
            if (!is_declared_by_target(cls, declarations[j])) {
                const auto prefix = method.template_prefix.empty() ? std::string{} : fmt::format("        {}\n", method.template_prefix);
                access.append("    struct {} : {} {{\n{}        static constexpr auto gentest_method_{} = {};\n    }};\n", helper,
                              declarations[j].declaring_class, prefix, i, ref);
                continue;
            }
            if (!method.template_prefix.empty()) {
                own.append("        {}\n", method.template_prefix);
            }
            own.append("        static constexpr auto gentest_method_{} = {};\n", i, ref);
        }

        // EXPECT_CALL needs only a name that selects a single mock method. The
        // target itself provides it, unless the name is protected or ambiguous.
        if (name_counts[method.method_name] != 1 || (!method.is_protected && !method.has_ambiguous_name)) {
            continue;
        }
        const auto type_parts = render_method_type_parts(cls, method);
        if (method.is_overloaded_operator) {
            // MSVC rejects taking the protected operator's address through a
            // public using-declaration. Give EXPECT_CALL a public name whose
            // return type identifies the pointer already selected above.
            if (std::ranges::find(cls.unhidden_method_names, method.method_name) != cls.unhidden_method_names.end()) {
                if (!method.template_prefix.empty()) {
                    operators.append("        {}\n", method.template_prefix);
                }
                // MSVC fails to deduce a member function pointer when its return
                // type takes another member pointer as a template argument.
                operators.append("        struct GentestOperator_{} : ::gentest::detail::mocking::ProtectedOperator<"
                                 "{}::gentest_method_{}{}> {{}};\n",
                                 i, protected_access_class(cls, declarations.front(), i, 0), i, usage);
                if (method.template_prefix.empty()) {
                    // GCC reports a virtual operator as hidden unless the
                    // qualifiers match as well.
                    operators.append("        GentestOperator_{} {}({}){} {{ return {{}}; }}\n", i, method.method_name,
                                     type_parts.parameter_types, cv_ref_qualifiers_for(method.qualifiers));
                    // A direct declaration could override a virtual operator.
                    names.append("        using ::gentest::mock<{}>::GentestOperators::{};\n", fq_type, method.method_name);
                } else {
                    // MSVC cannot deduce the class of a member template named
                    // through a using-declaration, so declare it directly.
                    names.append("        {}\n", method.template_prefix);
                    names.append("        ::gentest::mock<{}>::GentestOperators::GentestOperator_{}{} {}({}) {{ return {{}}; }}\n", fq_type,
                                 i, usage, method.method_name, type_parts.parameter_types);
                }
            }
            continue;
        }
        if (!method.template_prefix.empty()) {
            names.append("        {}\n", method.template_prefix);
        }
        names.append("        static constexpr auto {} = {};\n", method.method_name, declaration_reference(cls, i, 0, usage));
    }

    const auto own_members = own.str();
    if (!own_members.empty()) {
        access.append("    struct GentestProtected : {} {{\n{}    }};\n", fq_type, own_members);
    }
    const auto operator_names = operators.str();
    if (!operator_names.empty()) {
        access.append("    struct GentestOperators {{\n{}    }};\n", operator_names);
    }
    const auto target_names = names.str();
    if (target_names.empty()) {
        access.append("    using GentestTarget = {};\n", fq_type);
    } else {
        access.append("    struct GentestTarget : {}{} {{\n{}    }};\n", fq_type, operator_names.empty() ? "" : ", GentestOperators",
                      target_names);
    }
    return access.str();
}

std::string inherited_methods_declaration(const MockClassInfo &cls, const std::string &fq_type) {
    RenderBuffer members;
    for (std::size_t i = 0; i < cls.methods.size(); ++i) {
        const auto &method       = cls.methods[i];
        const auto  declarations = declarations_of(cls, method);
        for (std::size_t j = 0; j < declarations.size(); ++j) {
            if (!is_hidden_by_base_access(method, declarations[j])) {
                continue;
            }
            if (!method.template_prefix.empty()) {
                members.append("    {}\n", method.template_prefix);
            }
            members.append("    static constexpr auto method_{}_{} = {};\n", i, j,
                           named_declaration(method, declarations[j], declarations[j].declaring_class, template_usage_suffix(method)));
        }
    }

    const auto text = members.str();
    return text.empty() ? text : fmt::format("template <>\nstruct detail::mocking::InheritedMethods<{}> {{\n{}}};\n\n", fq_type, text);
}

std::string build_class_declaration(const MockClassInfo &cls) {
    RenderBuffer      header;
    const std::string fq_type = fmt::format("::{}", cls.qualified_name);
    header.append_raw(inherited_methods_declaration(cls, fq_type));
    header.append("template <>\nstruct mock<{}>", fq_type);
    if (cls.derive_for_virtual) {
        header.append(" final : public {}", fq_type);
    }
    header.append_raw(" {\n");

    header.append_raw(method_access_declarations(cls, fq_type));

    if (cls.derive_for_virtual) {
        header.append_raw(base_method_using_declarations(fq_type, cls.unhidden_method_names));
        header.append_raw(inherited_constructors_block(cls, fq_type));
    }
    header.append_raw(constructors_block(cls));
    if (!cls.methods.empty()) {
        header.append_raw(method_declarations_block(cls));
    }
    header.append_raw("\n");
    header.append_raw("  private:\n");
    header.append("    friend struct ::gentest::detail::MockAccess<mock<{}>>;\n", fq_type);
    header.append_raw("    mutable ::gentest::detail::mocking::InstanceState gentest_mock_state_;\n");
    header.append_raw("};\n\n");
    return header.str();
}

// Joins one condition per declaration of a method.
template <class Render> std::string any_declaration(const std::vector<MockMethodDeclarationInfo> &declarations, Render render) {
    std::string condition;
    for (std::size_t i = 0; i < declarations.size(); ++i) {
        const std::string term = render(i);
        if (term.empty()) {
            continue;
        }
        condition += condition.empty() ? "" : " ||\n                      ";
        condition += term;
    }
    return condition;
}

// Condition for a pointer that can name an instantiation of a member template
// of the target, empty when there are none. The instantiation itself cannot be
// recovered: the type of `&T::take<int &>` does not determine the argument of
// `template <class U> void take(U &&)`.
std::string names_member_template(const MockClassInfo &cls, std::string_view pointer_type) {
    const auto has_template = [&](bool is_static) {
        return std::ranges::any_of(
            cls.methods, [&](const MockMethodInfo &method) { return !method.template_prefix.empty() && method.is_static == is_static; });
    };
    std::string condition;
    if (has_template(false)) {
        condition = fmt::format("::gentest::detail::mocking::is_member_of<{}, ::{}>", pointer_type, cls.qualified_name);
    }
    if (has_template(true)) {
        condition += fmt::format("{}::gentest::detail::mocking::is_function_pointer<{}>", condition.empty() ? "" : " || ", pointer_type);
    }
    return condition.empty() ? condition : fmt::format("({})", condition);
}

// Excludes the final methods of the target, which have the same pointer types.
template <class Render> std::string excludes_final_methods(const MockClassInfo &cls, Render render) {
    std::string condition;
    for (const auto &method : cls.final_methods) {
        condition += fmt::format(" &&\n            !{}",
                                 render(named_declaration(method, method.declarations.front(), "::" + cls.qualified_name, {})));
    }
    return condition;
}

std::string build_mock_access(const MockClassInfo &cls, bool module_mode = false) {
    RenderBuffer      body;
    const std::string fq_type          = fmt::format("::{}", cls.qualified_name);
    const char       *false_type_name  = module_mode ? "::gentest::detail::mocking::FalseType" : "std::false_type";
    const char       *true_type_name   = module_mode ? "::gentest::detail::mocking::TrueType" : "std::true_type";
    const char       *string_view_name = module_mode ? "::gentest::detail::mocking::StringView" : "std::string_view";
    const char       *string_name      = module_mode ? "::gentest::detail::mocking::String" : "std::string";
    const char       *size_type_name   = module_mode ? "::gentest::detail::mocking::SizeType" : "std::size_t";
    body.append("template <>\nstruct MockAccess<mock<{}>> {{\n", fq_type);
    std::vector<std::pair<std::string, std::string>> template_pointer_matchers;
    for (std::size_t i = 0; i < cls.methods.size(); ++i) {
        const auto        &method       = cls.methods[i];
        const auto         type_parts   = render_method_type_parts(cls, method);
        const std::string &pointer_type = type_parts.pointer_type;
        if (method.template_prefix.empty() || !supports_runtime_template_method_ptr_match(method)) {
            continue;
        }
        const std::string matcher_name = fmt::format("method_ptr_matches_template_{}", i);
        body.append("    template <class MethodPtr> struct {} : {} {{}};\n", matcher_name, false_type_name);
        body.append("    {}\n", template_prefix_without_defaults(method.template_prefix));
        body.append("    struct {}<{}> : {} {{}};\n\n", matcher_name, pointer_type, true_type_name);
        template_pointer_matchers.emplace_back(matcher_name, pointer_type);
    }

    // Expectations are stored under the identity and the signature of the
    // method that the mock overrides or declares, whichever declaration of it
    // the caller names.
    body.append_raw("    template <auto Method>\n");
    body.append("    static auto expect_constant([[maybe_unused]] mock<{0}> &instance, [[maybe_unused]] {1} method_name) {{\n", fq_type,
                string_view_name);
    body.append_raw("        using ::gentest::detail::mocking::ExpectationHandle;\n");
    body.append_raw("        using ::gentest::detail::mocking::MethodTraits;\n");
    body.append_raw("        using Signature = typename MethodTraits<decltype(Method)>::Signature;\n");
    std::string branch = "if constexpr";
    for (std::size_t index = 0; index < cls.methods.size(); ++index) {
        const auto &method = cls.methods[index];
        if (!method.template_prefix.empty()) {
            continue;
        }
        const auto type_parts   = render_method_type_parts(cls, method);
        const auto declarations = declarations_of(cls, method);
        body.append("        {} ({}) {{\n", branch, any_declaration(declarations, [&](std::size_t i) {
                        return fmt::format("::gentest::detail::mocking::same_method<Method, {}>()",
                                           declaration_reference(cls, index, i, {}));
                    }));
        body.append("            auto token = ::gentest::detail::mocking::method_constant_identity<{}>();\n",
                    declaration_reference(cls, index, 0, {}));
        body.append("            auto expectation = instance.gentest_mock_state_.template push_expectation<{}>(token, {}(method_name));\n",
                    type_parts.expectation_push_types, string_name);
        body.append("            return ExpectationHandle<{}>{{expectation, {}(method_name)}};\n", type_parts.signature, string_name);
        body.append_raw("        }\n");
        branch = "else if constexpr";
    }
    if (const std::string condition = names_member_template(cls, "decltype(Method)"); !condition.empty()) {
        body.append("        {} ({}{}) {{\n", branch, condition, excludes_final_methods(cls, [](const std::string &reference) {
                        return fmt::format("::gentest::detail::mocking::same_method<Method, {}>()", reference);
                    }));
        body.append_raw("            auto token = ::gentest::detail::mocking::method_constant_identity<Method>();\n");
        body.append("            auto expectation = ::gentest::detail::mocking::ExpectationPusher<Signature>::push("
                    "instance.gentest_mock_state_, token, {}(method_name));\n",
                    string_name);
        body.append("            return ExpectationHandle<Signature>{{expectation, {}(method_name)}};\n", string_name);
        body.append_raw("        }\n");
        branch = "else if constexpr";
    }
    if (branch == "if constexpr") {
        body.append_raw("        ::gentest::detail::mocking::reject_method<Method>();\n");
        body.append_raw("        return ExpectationHandle<Signature>{};\n");
    } else {
        body.append_raw("        else {\n");
        body.append_raw("            ::gentest::detail::mocking::reject_method<Method>();\n");
        body.append_raw("            return ExpectationHandle<Signature>{};\n");
        body.append_raw("        }\n");
    }
    body.append_raw("    }\n");
    body.append_raw("\n");
    body.append_raw("    template <class MethodPtr>\n");
    body.append("    static auto expect([[maybe_unused]] mock<{0}> &instance, [[maybe_unused]] MethodPtr method) {{\n", fq_type);
    body.append_raw("        using ::gentest::detail::mocking::ExpectationHandle;\n");
    body.append_raw("        using ::gentest::detail::mocking::MethodTraits;\n");
    body.append_raw("        using Signature = typename MethodTraits<MethodPtr>::Signature;\n");
    std::vector<std::string> compatibility_checks;
    compatibility_checks.reserve(cls.methods.size() + template_pointer_matchers.size());
    for (const auto &method : cls.methods) {
        const auto         type_parts   = render_method_type_parts(cls, method);
        const std::string &pointer_type = type_parts.pointer_type;
        if (!method.template_prefix.empty()) {
            if (!supports_runtime_template_method_ptr_match(method) && !pointer_type_depends_on_template_params(method, pointer_type)) {
                compatibility_checks.push_back(fmt::format("(::gentest::detail::mocking::same_v<MethodPtr, {}> ? 1u : 0u)", pointer_type));
            }
            continue;
        }
        compatibility_checks.push_back(fmt::format("(::gentest::detail::mocking::same_v<MethodPtr, {}> ? 1u : 0u)", pointer_type));
    }
    for (const auto &[matcher_name, _] : template_pointer_matchers) {
        compatibility_checks.push_back(fmt::format("({}<MethodPtr>::value ? 1u : 0u)", matcher_name));
    }
    if (!compatibility_checks.empty()) {
        std::string compatibility_expr;
        for (std::size_t i = 0; i < compatibility_checks.size(); ++i) {
            if (i != 0) {
                compatibility_expr += "\n            + ";
            }
            compatibility_expr += compatibility_checks[i];
        }
        body.append_raw("#if defined(_MSC_VER)\n");
        body.append("        constexpr {} compatible_method_count = {};\n", size_type_name, compatibility_expr);
        body.append_raw("        if constexpr (compatible_method_count > 1) {\n");
        body.append("            ::gentest::detail::record_failure(\"ambiguous mock method pointer for {0}; use EXPECT_CALL(...) or "
                    "gentest::expect<&T::method>(mock, \\\"name\\\") to select the exact method\");\n",
                    escape_string(fq_type));
        body.append_raw("            return ExpectationHandle<Signature>{};\n");
        body.append_raw("        }\n");
        body.append_raw("#endif\n");
    }
    for (std::size_t index = 0; index < cls.methods.size(); ++index) {
        const auto &method = cls.methods[index];
        if (!method.template_prefix.empty()) {
            continue;
        }
        const auto        type_parts   = render_method_type_parts(cls, method);
        const auto        declarations = declarations_of(cls, method);
        const std::string name         = escape_string(fmt::format("::{}", method.qualified_name));
        const auto        names_method = [&](std::size_t i) {
            return fmt::format("::gentest::detail::mocking::names_method(method, {})", declaration_reference(cls, index, i, {}));
        };
        body.append("        if constexpr (::gentest::detail::mocking::same_v<Signature, {}>) {{\n", type_parts.signature);
        body.append("            if ({}) {{\n", any_declaration(declarations, [&](std::size_t i) {
                        return declarations[i].return_type == method.return_type ? names_method(i) : std::string{};
                    }));
        body.append("                auto token = ::gentest::detail::mocking::method_constant_identity<{}>();\n",
                    declaration_reference(cls, index, 0, {}));
        body.append("                auto expectation = instance.gentest_mock_state_.template push_expectation<{}>(token, \"{}\");\n",
                    type_parts.expectation_push_types, name);
        body.append("                return ExpectationHandle<{}>{{expectation, \"{}\"}};\n", type_parts.signature, name);
        body.append_raw("            }\n");
        body.append_raw("        }\n");
    }
    for (std::size_t index = 0; index < cls.methods.size(); ++index) {
        const auto &method       = cls.methods[index];
        const auto  declarations = declarations_of(cls, method);
        for (std::size_t i = 0; i < declarations.size(); ++i) {
            if (!method.template_prefix.empty() || declarations[i].return_type == method.return_type) {
                continue;
            }
            body.append("        if constexpr (::gentest::detail::mocking::same_v<Signature, {}({})>) {{\n", declarations[i].return_type,
                        join_rendered_parameter_list(method.parameters, false));
            body.append("            if (::gentest::detail::mocking::names_method(method, {})) {{\n",
                        declaration_reference(cls, index, i, {}));
            body.append("                ::gentest::detail::mocking::reject_covariant_method_pointer(\"{}\");\n", escape_string(fq_type));
            body.append_raw("                return ExpectationHandle<Signature>{};\n");
            body.append_raw("            }\n");
            body.append_raw("        }\n");
        }
    }
    if (const std::string condition = names_member_template(cls, "MethodPtr"); !condition.empty()) {
        body.append("        if constexpr ({}) {{\n", condition);
        body.append("            if (true{}) {{\n", excludes_final_methods(cls, [](const std::string &reference) {
                        return fmt::format("::gentest::detail::mocking::names_method(method, {})", reference);
                    }));
        body.append_raw("                auto token = instance.gentest_mock_state_.identify(method);\n");
        body.append_raw("                auto expectation = ::gentest::detail::mocking::ExpectationPusher<Signature>::push("
                        "instance.gentest_mock_state_, token, \"(mock method)\");\n");
        body.append_raw("                return ExpectationHandle<Signature>{expectation, \"(mock method)\"};\n");
        body.append_raw("            }\n");
        body.append_raw("        }\n");
    }
    body.append("        ::gentest::detail::mocking::reject_method_pointer(\"{}\");\n", escape_string(fq_type));
    body.append_raw("        return ExpectationHandle<Signature>{};\n");
    body.append_raw("    }\n");
    body.append_raw("\n");
    body.append("    static void set_nice(mock<{0}> &instance, bool v) {{ instance.gentest_mock_state_.set_nice(v); }}\n", fq_type);
    body.append_raw("};\n\n");
    return body.str();
}

std::string method_definition(const MockClassInfo &cls, std::size_t index) {
    const auto       &method = cls.methods[index];
    RenderBuffer      def;
    const std::string fq_type    = fmt::format("::{}", cls.qualified_name);
    const auto        type_parts = render_method_type_parts(method);
    if (!method.template_prefix.empty()) {
        def.append("{}\n", method.template_prefix);
    }
    def.append("{} {{", render_method_declaration(fmt::format("gentest::mock<{}>::", fq_type), type_parts));
    def.append_raw("\n");
    const std::string tpl_usage = template_usage_suffix(method);
    def.append_raw(dispatch_block("    ", cls, index, tpl_usage));
    def.append_raw("}\n");
    return def.str();
}

struct DefinitionIncludeBlock {
    std::string text;
    std::string error;
};

struct SourcePathAlias {
    std::filesystem::path canonical_prefix;
    std::filesystem::path visible_prefix;
};

[[nodiscard]] std::filesystem::path normalize_absolute_lexical(std::filesystem::path path) {
    std::error_code ec;
    if (path.is_relative()) {
        const std::filesystem::path abs = std::filesystem::absolute(path, ec);
        if (!ec) {
            path = abs;
        }
    }
    return path.lexically_normal();
}

[[nodiscard]] std::vector<SourcePathAlias> build_source_path_aliases(const CollectorOptions &options) {
    namespace fs = std::filesystem;
    std::vector<SourcePathAlias> aliases;
    std::error_code              ec;

    for (const auto &source : options.sources) {
        fs::path visible = normalize_absolute_lexical(source);
        ec.clear();
        const fs::path canonical = fs::weakly_canonical(visible, ec).lexically_normal();
        if (ec || canonical.empty() || canonical == visible) {
            ec.clear();
            continue;
        }

        fs::path visible_cursor   = visible;
        fs::path canonical_cursor = canonical;
        while (!visible_cursor.empty() && !canonical_cursor.empty()) {
            if (visible_cursor == canonical_cursor) {
                break;
            }
            // Above the symlink the two paths are unrelated directories that
            // merely sit at the same distance from the source.
            const fs::path resolved_cursor = fs::weakly_canonical(visible_cursor, ec).lexically_normal();
            if (ec || resolved_cursor != canonical_cursor) {
                ec.clear();
                break;
            }
            aliases.push_back(SourcePathAlias{
                .canonical_prefix = canonical_cursor,
                .visible_prefix   = visible_cursor,
            });
            if (!visible_cursor.has_parent_path() || !canonical_cursor.has_parent_path()) {
                break;
            }
            visible_cursor   = visible_cursor.parent_path();
            canonical_cursor = canonical_cursor.parent_path();
        }
    }

    std::ranges::sort(aliases, [](const SourcePathAlias &lhs, const SourcePathAlias &rhs) {
        return lhs.canonical_prefix.generic_string().size() > rhs.canonical_prefix.generic_string().size();
    });
    const auto unique_tail = std::ranges::unique(aliases, [](const SourcePathAlias &lhs, const SourcePathAlias &rhs) {
        return lhs.canonical_prefix == rhs.canonical_prefix && lhs.visible_prefix == rhs.visible_prefix;
    });
    aliases.erase(unique_tail.begin(), unique_tail.end());
    return aliases;
}

[[nodiscard]] std::filesystem::path remap_to_visible_source_path(const std::filesystem::path        &path,
                                                                 const std::vector<SourcePathAlias> &aliases) {
    for (const auto &alias : aliases) {
        if (path == alias.canonical_prefix) {
            return alias.visible_prefix;
        }
        // Only paths below the aliased prefix are reached through it; a
        // relative path that climbs out (`../x`) names something else.
        const auto rel = path.lexically_relative(alias.canonical_prefix);
        if (!rel.empty() && !rel.is_absolute() && *rel.begin() != ".." && rel != ".") {
            return (alias.visible_prefix / rel).lexically_normal();
        }
    }
    return path;
}

// Returns the shortest spelling of `def_path` relative to a containing include
// root, or an empty path when no root contains it.
[[nodiscard]] std::filesystem::path spell_from_include_roots(const std::filesystem::path              &def_path,
                                                             const std::vector<std::filesystem::path> &include_roots) {
    namespace fs                = std::filesystem;
    const fs::path  visible_def = normalize_absolute_lexical(def_path);
    std::error_code ec;
    fs::path        canonical_def = fs::weakly_canonical(visible_def, ec);
    if (ec) {
        canonical_def.clear();
    }

    fs::path    best;
    std::size_t best_depth = 0;
    const auto  consider   = [&](const fs::path &file, const fs::path &root) {
        if (file.empty() || root.empty()) {
            return;
        }
        const fs::path rel = file.lexically_relative(root);
        if (rel.empty() || rel.is_absolute() || *rel.begin() == "..") {
            return;
        }
        const auto depth = static_cast<std::size_t>(std::distance(rel.begin(), rel.end()));
        if (best.empty() || depth < best_depth) {
            best       = rel;
            best_depth = depth;
        }
    };
    for (const auto &root : include_roots) {
        consider(visible_def, root);
        if (!canonical_def.empty()) {
            ec.clear();
            const fs::path canonical_root = fs::weakly_canonical(root, ec);
            if (!ec) {
                consider(canonical_def.lexically_normal(), canonical_root.lexically_normal());
            }
        }
    }
    return best;
}

DefinitionIncludeBlock build_definition_include_block(const CollectorOptions &options, const std::vector<const MockClassInfo *> &classes,
                                                      const std::vector<SourcePathAlias> &source_aliases) {
    namespace fs = std::filesystem;
    DefinitionIncludeBlock result;
    std::set<std::string>  includes;

    fs::path registry_dir = options.mock_registry_path.parent_path();
    if (registry_dir.empty()) {
        registry_dir = ".";
    }
    std::error_code ec;
    registry_dir = registry_dir.lexically_normal();

    std::vector<fs::path> include_roots;
    include_roots.reserve(options.mock_include_roots.size());
    for (const auto &root : options.mock_include_roots) {
        include_roots.push_back(normalize_absolute_lexical(root));
    }

    for (const auto *cls : classes) {
        if (!cls) {
            continue;
        }
        if (cls->definition_kind == MockClassInfo::DefinitionKind::NamedModule) {
            // Named modules cannot be recovered with a textual #include. The
            // consumer must make the type visible before injecting the
            // generated mock specializations.
            continue;
        }
        if (cls->definition_file.empty()) {
            result.error = fmt::format("mock renderer: missing definition file for '{}'", cls->qualified_name);
            return result;
        }

        fs::path def_path{cls->definition_file};
        def_path = def_path.lexically_normal();
        def_path = remap_to_visible_source_path(def_path, source_aliases);

        fs::path include_path = spell_from_include_roots(def_path, include_roots);
        // Avoid std::filesystem::proximate() here: it canonicalizes through the
        // host filesystem and can rewrite symlink-visible paths into real host
        // paths that are not usable from sandboxed or source-mounted builds.
        fs::path rel_path = def_path.lexically_relative(registry_dir);
        if (!include_path.empty()) {
            // Spelled like a user include, e.g. "fixture/service.hpp": valid in
            // the build tree and after installation of the mock target.
        } else if (!rel_path.empty() && !rel_path.is_absolute()) {
            include_path = std::move(rel_path);
        } else {
            // Cross-root/drive paths can legitimately fail to relativize. In
            // that case, fall back to an absolute include instead of failing.
            include_path = def_path;
        }
        if (include_path.empty()) {
            result.error = fmt::format("mock renderer: unable to resolve include path for '{}' (registry='{}', definition='{}')",
                                       cls->qualified_name, registry_dir.generic_string(), def_path.generic_string());
            return result;
        }
        includes.insert(include_path.generic_string());
    }

    RenderBuffer include_block;
    include_block.reserve(includes.size() * 48);
    for (const auto &path : includes) {
        include_block.append("#include \"{}\"\n", path);
    }
    if (!includes.empty()) {
        include_block.append_raw("\n");
    }
    result.text = include_block.str();
    return result;
}

std::string generate_empty_registry_header(std::string_view label) {
    return fmt::format("#pragma once\n\n// gentest_codegen: no mocks discovered for domain '{}'.\n", label);
}

std::string generate_empty_implementation_header(std::string_view label) {
    return fmt::format(
        "#pragma once\n\nnamespace gentest {{\n// gentest_codegen: no mocks discovered for domain '{}'.\n}} // namespace gentest\n", label);
}

void append_mock_implementation(RenderBuffer &impl, const MockClassInfo &cls) {
    const std::string fq_type = fmt::format("::{}", cls.qualified_name);
    if (cls.has_accessible_default_ctor) {
        // Spell out state initialization so imported-module mocks do not rely
        // on compiler defaulting behavior for InstanceState.
        impl.append("inline mock<{0}>::mock() : gentest_mock_state_{{}} {{}}\n", fq_type);
    }
    for (const auto &ctor : cls.constructors) {
        if (!ctor.template_prefix.empty()) {
            impl.append("{}\n", template_prefix_without_defaults(ctor.template_prefix));
        }
        impl.append("inline mock<{0}>::mock(", fq_type);
        impl.append("{}", join_parameter_list(ctor.parameters));
        impl.append_raw(")");
        if (ctor.is_noexcept) {
            impl.append_raw(" noexcept");
        }
        if (cls.derive_for_virtual) {
            impl.append_raw(" : ");
            impl.append("{}", fq_type);
            impl.append_raw("(");
            for (std::size_t i = 0; i < ctor.parameters.size(); ++i) {
                if (i != 0)
                    impl.append_raw(", ");
                const auto &p = ctor.parameters[i];
                impl.append("{}", argument_expr(p));
            }
            impl.append_raw("), gentest_mock_state_{}");
            impl.append_raw(" {}\n");
        } else {
            impl.append_raw(" : gentest_mock_state_{} {\n");
            for (const auto &p : ctor.parameters) {
                impl.append("    {}\n", unused_parameter_statement(p));
            }
            impl.append_raw("}\n");
        }
        impl.append_raw("\n");
    }
    impl.append("inline mock<{0}>::~mock() {{ this->gentest_mock_state_.verify_all(); }}\n\n", fq_type);
    for (std::size_t index = 0; index < cls.methods.size(); ++index) {
        if (!cls.methods[index].template_prefix.empty())
            continue; // defined inline in class declaration
        std::string def = method_definition(cls, index);
        // Prefix with inline to be ODR-safe if included in multiple TUs
        def.insert(0, "inline ");
        impl.append_raw(def);
        impl.append_raw("\n");
    }
    impl.append_raw("\n");
}

std::string generate_implementation_header(const std::vector<const MockClassInfo *> &mocks) {
    if (mocks.empty()) {
        return generate_empty_implementation_header("empty");
    }

    RenderBuffer impl;
    impl.reserve(mocks.size() * 256);
    impl.append_raw(tpl::mocks::impl_preamble);
    // Note: Include order matters. This header is intended to be included
    // after the test sources (so original types are complete) and after
    // including gentest/mock.h in the including TU.

    impl.append_raw(tpl::mocks::lint_off);
    impl.append_raw("namespace gentest {\n\n");
    for (const auto *cls : mocks) {
        append_mock_implementation(impl, *cls);
    }
    impl.append_raw("} // namespace gentest\n");
    impl.append_raw(tpl::mocks::lint_on);
    return impl.str();
}

bool has_volatile_qualifier(const MockMethodInfo &method) {
    return method.qualifiers.cv == MockMethodCvQualifier::Volatile || method.qualifiers.cv == MockMethodCvQualifier::ConstVolatile;
}

using ThirdPartyMethodRenderer    = std::string (*)(std::size_t method_index, const MockClassInfo &cls, const MockMethodInfo &method);
using ThirdPartyUnsupportedReason = std::string (*)(const MockClassInfo &cls, const MockMethodInfo &method);

struct ThirdPartyBackendSpec {
    std::string_view            name;
    std::string_view            include;
    ThirdPartyMethodRenderer    render_method            = nullptr;
    ThirdPartyUnsupportedReason extra_unsupported_reason = nullptr;
};

std::string gmock_method(std::size_t method_index, const MockClassInfo &cls, const MockMethodInfo &method);
std::string trompeloeil_method(std::size_t method_index, const MockClassInfo &cls, const MockMethodInfo &method);
std::string trompeloeil_unsupported_reason(const MockClassInfo &cls, const MockMethodInfo &method);

const ThirdPartyBackendSpec *third_party_backend(MockBackend backend) {
    static constexpr ThirdPartyBackendSpec kGMock{
        .name          = "gmock",
        .include       = "gmock/gmock.h",
        .render_method = gmock_method,
    };
    static constexpr ThirdPartyBackendSpec kTrompeloeil{
        .name                     = "trompeloeil",
        .include                  = "trompeloeil/mock.hpp",
        .render_method            = trompeloeil_method,
        .extra_unsupported_reason = trompeloeil_unsupported_reason,
    };

    switch (backend) {
    case MockBackend::GMock: return &kGMock;
    case MockBackend::Trompeloeil: return &kTrompeloeil;
    case MockBackend::Gentest: break;
    }
    return nullptr;
}

std::string third_party_backend_name(MockBackend backend) {
    if (const auto *spec = third_party_backend(backend)) {
        return std::string(spec->name);
    }
    return "gentest";
}

std::string third_party_unsupported_reason(const ThirdPartyBackendSpec &backend, const MockClassInfo &cls, const MockMethodInfo &method) {
    if (!method.template_prefix.empty()) {
        return fmt::format("{} mock backend does not support member function templates: {}::{}", backend.name, cls.qualified_name,
                           method.method_name);
    }
    if (method.is_static) {
        return fmt::format("{} mock backend does not support static methods: {}::{}", backend.name, cls.qualified_name, method.method_name);
    }
    if (method.is_final) {
        return fmt::format("{} mock backend does not support final methods: {}::{}", backend.name, cls.qualified_name, method.method_name);
    }
    if (has_volatile_qualifier(method)) {
        return fmt::format("{} mock backend does not support volatile-qualified methods: {}::{}", backend.name, cls.qualified_name,
                           method.method_name);
    }
    if (method.is_variadic) {
        return fmt::format("{} mock backend does not support C-style variadic methods: {}::{}", backend.name, cls.qualified_name,
                           method.method_name);
    }
    if (method.is_overloaded_operator || method.is_conversion_operator || method.method_name.starts_with("operator ")) {
        return fmt::format("{} mock backend does not support operator mocks: {}::{}", backend.name, cls.qualified_name, method.method_name);
    }
    if (backend.extra_unsupported_reason != nullptr) {
        return backend.extra_unsupported_reason(cls, method);
    }
    return {};
}

std::string third_party_return_alias(std::size_t method_index) { return fmt::format("MockReturn{}_", method_index); }

std::string third_party_arg_alias(std::size_t method_index, std::size_t param_index) {
    return fmt::format("MockArg{}_{}_", method_index, param_index);
}

std::string third_party_mock_class_name(const MockClassInfo &cls) {
    std::string type_name;
    (void)split_namespace_and_type(cls.qualified_name, type_name);
    return type_name + "Mock";
}

std::string third_party_mock_namespace(const MockClassInfo &cls) {
    std::string type_name;
    const auto  ns = split_namespace_and_type(cls.qualified_name, type_name);
    if (ns.empty()) {
        return "mocks";
    }
    return ns + "::mocks";
}

bool third_party_is_template_specialized_target(const MockClassInfo &cls) {
    return cls.is_template_specialization || cls.qualified_name.find('<') != std::string::npos;
}

bool same_lexical_path(std::string_view lhs, std::string_view rhs) {
    if (lhs.empty() || rhs.empty()) {
        return false;
    }
    return normalize_absolute_lexical(std::filesystem::path{lhs}) == normalize_absolute_lexical(std::filesystem::path{rhs});
}

std::string third_party_unsupported_class_reason(const ThirdPartyBackendSpec &backend, const MockClassInfo &cls) {
    if (third_party_is_template_specialized_target(cls)) {
        return fmt::format("{} mock backend does not support template-specialized target types: {}", backend.name, cls.qualified_name);
    }
    if (!cls.enclosing_record_scope.empty()) {
        return fmt::format("{} mock backend does not support nested target types: {} is nested in {}", backend.name, cls.qualified_name,
                           cls.enclosing_record_scope);
    }
    for (const auto &use_file : cls.use_files) {
        if (same_lexical_path(cls.definition_file, use_file)) {
            return fmt::format("{} third-party mock targets must be declared in a header separate from the mocked target definition: {}",
                               backend.name, cls.qualified_name);
        }
    }
    return {};
}

std::string third_party_overload_signature_key(const MockMethodInfo &method, std::size_t arity) {
    std::string key;
    key.reserve(method.method_name.size() + arity * 32 + 8);
    key += method.method_name;
    key += '\0';
    key += static_cast<char>('0' + static_cast<int>(method.qualifiers.cv));
    key += static_cast<char>('0' + static_cast<int>(method.qualifiers.ref));
    key += '\0';
    for (std::size_t i = 0; i < arity; ++i) {
        key += method.parameters[i].type;
        key += '\0';
    }
    return key;
}

std::string third_party_default_overload_collision_reason(const ThirdPartyBackendSpec &backend, const MockClassInfo &cls) {
    std::set<std::string> declared_signatures;
    for (const auto &method : cls.methods) {
        declared_signatures.insert(third_party_overload_signature_key(method, method.parameters.size()));
    }

    std::set<std::string> generated_signatures;
    for (const auto &method : cls.methods) {
        const std::size_t first_default = first_trailing_default_arg(method);
        if (first_default == method.parameters.size()) {
            continue;
        }
        for (std::size_t arity = first_default; arity < method.parameters.size(); ++arity) {
            const std::string signature = third_party_overload_signature_key(method, arity);
            if (declared_signatures.contains(signature) || !generated_signatures.insert(signature).second) {
                return fmt::format("{} mock backend cannot preserve default arguments: default-argument overload for {} would collide with "
                                   "another generated overload",
                                   backend.name, method.qualified_name);
            }
        }
    }
    return {};
}

std::string third_party_type_aliases(std::size_t method_index, const MockMethodInfo &method) {
    RenderBuffer out;
    out.append("    using {} = {};\n", third_party_return_alias(method_index), method.return_type);
    for (std::size_t i = 0; i < method.parameters.size(); ++i) {
        out.append("    using {} = {};\n", third_party_arg_alias(method_index, i), method.parameters[i].type);
    }
    return out.str();
}

std::string third_party_constructor_forwarding_args(const std::vector<MockParamInfo> &params) {
    std::string args;
    for (std::size_t i = 0; i < params.size(); ++i) {
        if (i != 0) {
            args += ", ";
        }
        args += argument_expr(params[i]);
    }
    return args;
}

std::string third_party_constructor_body(const MockClassInfo &cls, const MockCtorInfo &ctor, std::string_view fq_type,
                                         std::string_view mock_class_name) {
    RenderBuffer body;
    if (!ctor.template_prefix.empty()) {
        body.append("    {}", ctor.template_prefix);
        body.append_raw("\n");
    }
    if (ctor.is_explicit) {
        body.append_raw("    explicit ");
    } else {
        body.append_raw("    ");
    }
    body.append("{}({})", mock_class_name, join_parameter_list_with_defaults(ctor.parameters));
    if (ctor.is_noexcept) {
        body.append_raw(" noexcept");
    }
    if (cls.derive_for_virtual) {
        body.append(" : {}({})", fq_type, third_party_constructor_forwarding_args(ctor.parameters));
    }
    body.append_raw(" {\n");
    if (!cls.derive_for_virtual) {
        for (const auto &param : ctor.parameters) {
            body.append("        {}\n", unused_parameter_statement(param));
        }
    }
    body.append_raw("    }\n");
    return body.str();
}

std::string third_party_constructors_block(const MockClassInfo &cls, std::string_view fq_type, std::string_view mock_class_name) {
    RenderBuffer block;
    if (cls.has_accessible_default_ctor) {
        block.append("    {}() = default;\n", mock_class_name);
    }
    if (cls.inherits_constructors && !cls.derive_for_virtual) {
        const auto condition = fmt::format("(!::std::is_same_v<::std::remove_cvref_t<GentestArgs>, {0}> && ...) &&\n"
                                           "                 (::std::is_constructible_v<{1}, GentestArgs...> ||\n"
                                           "                  requires {{ {1}{{::std::declval<GentestArgs>()...}}; }})",
                                           mock_class_name, fq_type);
        block.append_raw(inherited_constructor_template(mock_class_name, condition));
    }
    for (const auto &ctor : cls.constructors) {
        block.append_raw(third_party_constructor_body(cls, ctor, fq_type, mock_class_name));
    }
    block.append("    ~{}()", mock_class_name);
    if (cls.has_virtual_destructor && cls.derive_for_virtual) {
        block.append_raw(" override");
    }
    block.append_raw(" = default;\n");
    return block.str();
}

std::string gmock_specs(const MockClassInfo &cls, const MockMethodInfo &method) {
    std::vector<std::string> specs;
    if (method.qualifiers.cv == MockMethodCvQualifier::Const) {
        specs.emplace_back("const");
    }
    if (method.qualifiers.is_noexcept) {
        specs.emplace_back("noexcept");
    }
    switch (method.qualifiers.ref) {
    case MockMethodRefQualifier::LValue: specs.emplace_back("ref(&)"); break;
    case MockMethodRefQualifier::RValue: specs.emplace_back("ref(&&)"); break;
    case MockMethodRefQualifier::None: break;
    }
    if (cls.derive_for_virtual && method.is_virtual) {
        specs.emplace_back("override");
    }
    std::string out;
    for (std::size_t i = 0; i < specs.size(); ++i) {
        if (i != 0) {
            out += ", ";
        }
        out += specs[i];
    }
    return out;
}

std::string gmock_arg_alias_tuple(std::size_t method_index, const MockMethodInfo &method) {
    if (method.parameters.empty()) {
        return "()";
    }
    std::string out = "(";
    for (std::size_t i = 0; i < method.parameters.size(); ++i) {
        if (i != 0) {
            out += ", ";
        }
        out += third_party_arg_alias(method_index, i);
    }
    out += ')';
    return out;
}

std::string gmock_method(std::size_t method_index, const MockClassInfo &cls, const MockMethodInfo &method) {
    return fmt::format("    MOCK_METHOD({}, {}, {}, ({}));\n", third_party_return_alias(method_index), method.method_name,
                       gmock_arg_alias_tuple(method_index, method), gmock_specs(cls, method));
}

std::string trompeloeil_unsupported_reason(const MockClassInfo &cls, const MockMethodInfo &method) {
    if (method.qualifiers.ref != MockMethodRefQualifier::None) {
        return fmt::format("trompeloeil mock backend does not support ref-qualified methods: {}::{}", cls.qualified_name,
                           method.method_name);
    }
    return {};
}

std::size_t first_trailing_default_arg(const MockMethodInfo &method) {
    std::size_t first_default = method.parameters.size();
    for (std::size_t i = 0; i < method.parameters.size(); ++i) {
        if (!method.parameters[i].default_arg.empty()) {
            first_default = i;
            break;
        }
    }
    if (first_default == method.parameters.size()) {
        return method.parameters.size();
    }
    for (std::size_t i = first_default; i < method.parameters.size(); ++i) {
        if (method.parameters[i].default_arg.empty()) {
            return method.parameters.size();
        }
    }
    return first_default;
}

std::string third_party_default_overload_receiver(std::string_view mock_class_name, const MockMethodInfo &method) {
    if (method.qualifiers.ref != MockMethodRefQualifier::RValue) {
        return "this->";
    }
    if (method.qualifiers.cv == MockMethodCvQualifier::Const) {
        return fmt::format("static_cast<const {} &&>(*this).", mock_class_name);
    }
    return fmt::format("static_cast<{} &&>(*this).", mock_class_name);
}

std::string third_party_default_overload_param_list(std::size_t method_index, const MockMethodInfo &method, std::size_t arity) {
    std::string out;
    for (std::size_t i = 0; i < arity; ++i) {
        if (i != 0) {
            out += ", ";
        }
        out += third_party_arg_alias(method_index, i);
        out += ' ';
        out += method.parameters[i].name;
    }
    return out;
}

std::string third_party_default_overload_call_args(const MockMethodInfo &method, std::size_t arity) {
    std::string out;
    for (std::size_t i = 0; i < method.parameters.size(); ++i) {
        if (i != 0) {
            out += ", ";
        }
        // Forward like the mocked method itself: a by-value `std::unique_ptr`
        // or an rvalue reference cannot be passed on as an lvalue.
        out += i < arity ? argument_expr(method.parameters[i]) : method.parameters[i].default_arg;
    }
    return out;
}

std::string third_party_default_overload_qualifiers(std::string_view mock_class_name, const MockMethodInfo &method, std::size_t arity) {
    std::string out = cv_ref_qualifiers_for(method.qualifiers);
    if (method.qualifiers.is_noexcept) {
        out += " noexcept(noexcept(";
        out += third_party_default_overload_receiver(mock_class_name, method);
        out += method.method_name;
        out += '(';
        out += third_party_default_overload_call_args(method, arity);
        out += ")))";
    }
    return out;
}

std::string third_party_default_overloads(std::size_t method_index, std::string_view mock_class_name, const MockMethodInfo &method) {
    const std::size_t first_default = first_trailing_default_arg(method);
    if (first_default == method.parameters.size()) {
        return {};
    }

    RenderBuffer out;
    for (std::size_t arity = first_default; arity < method.parameters.size(); ++arity) {
        out.append("    {} {}({}){}", third_party_return_alias(method_index), method.method_name,
                   third_party_default_overload_param_list(method_index, method, arity),
                   third_party_default_overload_qualifiers(mock_class_name, method, arity));
        out.append_raw(" {");
        out.append_raw("\n        ");
        if (method.return_type != "void") {
            out.append_raw("return ");
        }
        out.append("{}{}({});\n", third_party_default_overload_receiver(mock_class_name, method), method.method_name,
                   third_party_default_overload_call_args(method, arity));
        out.append_raw("    }\n");
    }
    return out.str();
}

std::string trompeloeil_signature(std::size_t method_index, const MockMethodInfo &method) {
    std::string out = third_party_return_alias(method_index);
    out += '(';
    for (std::size_t i = 0; i < method.parameters.size(); ++i) {
        if (i != 0) {
            out += ", ";
        }
        out += third_party_arg_alias(method_index, i);
    }
    out += ')';
    switch (method.qualifiers.ref) {
    case MockMethodRefQualifier::LValue: out += " &"; break;
    case MockMethodRefQualifier::RValue: out += " &&"; break;
    case MockMethodRefQualifier::None: break;
    }
    return out;
}

std::string trompeloeil_specs(const MockClassInfo &cls, const MockMethodInfo &method) {
    std::vector<std::string> specs;
    if (method.qualifiers.is_noexcept) {
        specs.emplace_back("noexcept");
    }
    if (cls.derive_for_virtual && method.is_virtual) {
        specs.emplace_back("override");
    }
    std::string out;
    for (std::size_t i = 0; i < specs.size(); ++i) {
        if (i == 0) {
            out += ", ";
        } else {
            out += ' ';
        }
        out += specs[i];
    }
    return out;
}

std::string trompeloeil_method(std::size_t method_index, const MockClassInfo &cls, const MockMethodInfo &method) {
    const bool is_const = method.qualifiers.cv == MockMethodCvQualifier::Const;
    return fmt::format("    {}{}({}, {}{});\n", is_const ? "MAKE_CONST_MOCK" : "MAKE_MOCK", method.parameters.size(), method.method_name,
                       trompeloeil_signature(method_index, method), trompeloeil_specs(cls, method));
}

std::string build_third_party_class_declaration(const ThirdPartyBackendSpec &backend, const MockClassInfo &cls) {
    RenderBuffer      header;
    const std::string fq_type   = fmt::format("::{}", cls.qualified_name);
    const std::string mock_ns   = third_party_mock_namespace(cls);
    const std::string mock_name = third_party_mock_class_name(cls);
    header.append_raw(open_namespaces(mock_ns));
    header.append("struct {}", mock_name);
    if (cls.derive_for_virtual) {
        header.append(" final : public {}", fq_type);
    }
    header.append_raw(" {\n");
    header.append("    using GentestTarget = {};\n", fq_type);
    if (cls.derive_for_virtual) {
        header.append_raw(base_method_using_declarations(fq_type, cls.unhidden_method_names));
        header.append_raw(inherited_constructors_block(cls, fq_type));
    }
    header.append_raw(third_party_constructors_block(cls, fq_type, mock_name));
    if (!cls.methods.empty()) {
        header.append_raw("\n");
    }
    for (std::size_t i = 0; i < cls.methods.size(); ++i) {
        const auto &method = cls.methods[i];
        header.append_raw(third_party_type_aliases(i, method));
        header.append_raw(backend.render_method(i, cls, method));
        header.append_raw(third_party_default_overloads(i, mock_name, method));
        header.append_raw("\n");
    }
    header.append_raw("};\n\n");
    header.append_raw(close_namespaces(mock_ns));
    header.append_raw("\n");
    return header.str();
}

std::string generate_empty_third_party_registry_header(std::string_view label) {
    return fmt::format("#pragma once\n\n// gentest_codegen: no {} mocks discovered.\n", label);
}

std::string generate_third_party_registry_header(const ThirdPartyBackendSpec &backend, const CollectorOptions &options,
                                                 const std::vector<const MockClassInfo *> &classes,
                                                 const std::vector<SourcePathAlias>       &source_aliases) {
    RenderBuffer header;
    header.reserve(classes.size() * 256);
    header.append_raw("// This file is auto-generated by gentest_codegen.\n");
    header.append_raw("// Do not edit manually.\n\n");
    header.append_raw("#pragma once\n\n");
    header.append("#include <{}>\n", backend.include);
    // Types may be spelled through ::std::type_identity_t or ::std::va_list.
    header.append_raw("#include <cstdarg>\n#include <type_traits>\n\n");
    const DefinitionIncludeBlock include_block = build_definition_include_block(options, classes, source_aliases);
    if (!include_block.error.empty()) {
        return {};
    }
    header.append_raw(include_block.text);
    header.append_raw(tpl::mocks::lint_off);
    for (const auto *cls : classes) {
        header.append_raw(build_third_party_class_declaration(backend, *cls));
    }
    header.append_raw(tpl::mocks::lint_on);
    return header.str();
}

std::string generate_third_party_implementation_header(std::string_view backend_name) {
    return fmt::format("#pragma once\n\n// gentest_codegen: {} mock implementations are generated inline by the backend macros.\n",
                       backend_name);
}

MockRenderResult render_third_party_mocks(const CollectorOptions &options, const std::vector<MockClassInfo> &mocks) {
    MockRenderResult result;
    const auto       domains = gentest::codegen::build_mock_output_domains(options);
    const auto      *backend = third_party_backend(options.mock_backend);
    if (backend == nullptr) {
        result.error =
            fmt::format("mock renderer: backend '{}' is not a third-party mock backend", third_party_backend_name(options.mock_backend));
        return result;
    }

    std::vector<const MockClassInfo *> classes;
    classes.reserve(mocks.size());
    for (const auto &cls : mocks) {
        if (cls.definition_kind != MockClassInfo::DefinitionKind::HeaderLike) {
            result.error = fmt::format("{} mock backend only supports header-based mock targets; '{}' is owned by named module '{}'",
                                       backend->name, cls.qualified_name, cls.definition_module_name);
            return result;
        }
        if (const std::string unsupported = third_party_unsupported_class_reason(*backend, cls); !unsupported.empty()) {
            result.error = unsupported;
            return result;
        }
        if (const std::string collision = third_party_default_overload_collision_reason(*backend, cls); !collision.empty()) {
            result.error = collision;
            return result;
        }
        for (const auto &method : cls.methods) {
            if (const std::string unsupported = third_party_unsupported_reason(*backend, cls, method); !unsupported.empty()) {
                result.error = unsupported;
                return result;
            }
        }
        classes.push_back(&cls);
    }
    std::ranges::sort(classes, {}, [](const MockClassInfo *cls) { return cls->qualified_name; });

    const auto header_domain =
        std::ranges::find_if(domains, [](const MockOutputDomainPlan &domain) { return domain.kind == MockOutputDomainPlan::Kind::Header; });
    if (header_domain == domains.end()) {
        result.error = "mock renderer: internal error: missing header mock domain";
        return result;
    }

    MockOutputs out;
    const auto  source_aliases = build_source_path_aliases(options);
    out.additional_files.push_back(MockGeneratedFile{
        .path    = header_domain->registry_path,
        .content = classes.empty() ? generate_empty_third_party_registry_header("header")
                                   : generate_third_party_registry_header(*backend, options, classes, source_aliases),
    });
    if (out.additional_files.back().content.empty() && !classes.empty()) {
        const DefinitionIncludeBlock include_block = build_definition_include_block(options, classes, source_aliases);
        result.error = include_block.error.empty() ? "mock renderer: failed to render third-party mock registry" : include_block.error;
        return result;
    }
    out.additional_files.push_back(MockGeneratedFile{
        .path    = header_domain->impl_path,
        .content = generate_third_party_implementation_header(backend->name),
    });
    for (const auto &domain : domains) {
        if (domain.kind != MockOutputDomainPlan::Kind::NamedModule) {
            continue;
        }
        out.additional_files.push_back(MockGeneratedFile{
            .path    = domain.registry_path,
            .content = generate_empty_third_party_registry_header(domain.module_name),
        });
        out.additional_files.push_back(MockGeneratedFile{
            .path    = domain.impl_path,
            .content = generate_third_party_implementation_header(backend->name),
        });
    }
    out.registry_header       = generate_dispatcher_header(header_domain->registry_path);
    out.implementation_header = generate_dispatcher_header(header_domain->impl_path);
    result.outputs            = std::move(out);
    return result;
}

std::string generate_dispatcher_header(const std::filesystem::path &included_file) {
    RenderBuffer out;
    out.append_raw("// This file is auto-generated by gentest_codegen.\n");
    out.append_raw("// Do not edit manually.\n\n");
    out.append_raw("#pragma once\n\n");
    out.append("#include \"{}\"\n\n", included_file.filename().generic_string());
    return out.str();
}

} // namespace

// The native mock is the class `gentest::mock<T>`: a member function named
// `mock` would declare a constructor there.
std::string gentest_unsupported_reason(const MockClassInfo &cls) {
    for (const auto &method : cls.methods) {
        if (method.method_name == "mock") {
            return fmt::format(
                "gentest::mock<{0}>: cannot mock a method named 'mock' ({1}): the generated class is itself named 'mock', so "
                "the method would be read as a constructor. Rename the method or use the gmock or trompeloeil backend",
                cls.qualified_name, method.qualified_name);
        }
    }
    return {};
}

MockRenderResult render_gentest_mocks(const CollectorOptions &options, const std::vector<MockClassInfo> &mocks) {
    MockRenderResult result;
    for (const auto &cls : mocks) {
        if (std::string reason = gentest_unsupported_reason(cls); !reason.empty()) {
            result.error = std::move(reason);
            return result;
        }
    }
    const auto domains = gentest::codegen::build_mock_output_domains(options);

    std::vector<const MockClassInfo *> classes;
    classes.reserve(mocks.size());
    for (const auto &cls : mocks) {
        classes.push_back(&cls);
    }
    std::ranges::sort(classes, {}, [](const MockClassInfo *cls) { return cls->qualified_name; });

    const auto                                                          source_aliases = build_source_path_aliases(options);
    std::vector<const MockClassInfo *>                                  header_classes;
    std::unordered_map<std::string, std::vector<const MockClassInfo *>> module_classes;
    for (const auto *cls : classes) {
        if (cls->definition_kind == MockClassInfo::DefinitionKind::HeaderLike) {
            header_classes.push_back(cls);
            continue;
        }
        if (cls->definition_kind == MockClassInfo::DefinitionKind::NamedModule) {
            module_classes[cls->definition_module_name].push_back(cls);
        }
    }

    MockOutputs                              out;
    const std::vector<const MockClassInfo *> empty_classes;
    for (const auto &domain : domains) {
        const auto &domain_classes =
            domain.kind == MockOutputDomainPlan::Kind::Header ? header_classes : ([&]() -> const std::vector<const MockClassInfo *> & {
                const auto it = module_classes.find(domain.module_name);
                return it != module_classes.end() ? it->second : empty_classes;
            }());

        const std::string domain_label = domain.kind == MockOutputDomainPlan::Kind::Header ? std::string{"header"} : domain.module_name;

        std::string registry_content;
        if (domain_classes.empty()) {
            registry_content = generate_empty_registry_header(domain_label);
        } else {
            const DefinitionIncludeBlock include_block = build_definition_include_block(options, domain_classes, source_aliases);
            if (!include_block.error.empty()) {
                result.error = include_block.error;
                return result;
            }

            RenderBuffer header;
            header.reserve(domain_classes.size() * 256);
            header.append_raw(tpl::mocks::registry_preamble);
            header.append_raw(include_block.text);
            header.append_raw(tpl::mocks::lint_off);
            header.append_raw("namespace gentest {\n\n");
            for (const auto *cls : domain_classes) {
                header.append_raw(build_class_declaration(*cls));
            }
            header.append_raw("namespace detail {\n\n");
            for (const auto *cls : domain_classes) {
                header.append_raw(build_mock_access(*cls));
            }
            header.append_raw("} // namespace detail\n");
            header.append_raw("} // namespace gentest\n");
            header.append_raw(tpl::mocks::lint_on);
            registry_content = header.str();
        }

        const std::string impl_content =
            domain_classes.empty() ? generate_empty_implementation_header(domain_label) : generate_implementation_header(domain_classes);

        out.additional_files.push_back(MockGeneratedFile{
            .path    = domain.registry_path,
            .content = std::move(registry_content),
        });
        out.additional_files.push_back(MockGeneratedFile{
            .path    = domain.impl_path,
            .content = impl_content,
        });
    }

    const auto header_domain =
        std::ranges::find_if(domains, [](const MockOutputDomainPlan &domain) { return domain.kind == MockOutputDomainPlan::Kind::Header; });
    if (header_domain == domains.end()) {
        result.error = "mock renderer: internal error: missing header mock domain";
        return result;
    }

    out.registry_header       = generate_dispatcher_header(header_domain->registry_path);
    out.implementation_header = generate_dispatcher_header(header_domain->impl_path);
    result.outputs            = std::move(out);
    return result;
}

MockRenderResult render_mocks(const CollectorOptions &options, const std::vector<MockClassInfo> &mocks) {
    if (third_party_backend(options.mock_backend) != nullptr) {
        return render_third_party_mocks(options, mocks);
    }
    return render_gentest_mocks(options, mocks);
}

std::string render_module_mock_attachment(const MockClassInfo &mock) {
    RenderBuffer out;
    out.append_raw("\n// gentest_codegen: injected mock attachment.\n");
    out.append_raw(tpl::mocks::lint_off);
    out.append_raw("\n");
    out.append_raw("namespace gentest {\n\n");
    out.append_raw(build_class_declaration(mock));
    out.append_raw("namespace detail {\n\n");
    out.append_raw(build_mock_access(mock, true));
    out.append_raw("} // namespace detail\n\n");
    append_mock_implementation(out, mock);
    out.append_raw("} // namespace gentest\n");
    out.append_raw(tpl::mocks::lint_on);

    // The module may not include the headers that declare these names. It can
    // name va_list through <stdarg.h>, for example.
    static constexpr std::pair<std::string_view, std::string_view> kExportedNames[] = {
        {"::std::type_identity_t<", "::gentest::detail::mocking::TypeIdentity<"},
        {"::std::decay_t<::std::va_list>", "::gentest::detail::mocking::VaListPointer"},
        {"::std::decay_t<const ::std::va_list>", "::gentest::detail::mocking::ConstVaListPointer"},
        {"::std::va_list", "::gentest::detail::mocking::VaList"},
    };
    std::string text = out.str();
    for (const auto &[name, exported] : kExportedNames) {
        for (auto pos = text.find(name); pos != std::string::npos; pos = text.find(name, pos + exported.size())) {
            text.replace(pos, name.size(), exported);
        }
    }
    return text;
}

} // namespace gentest::codegen::render
