#include "mock_discovery.hpp"

#include "log.hpp"
#include "mock_default_argument.hpp"
#include "mock_type_printer.hpp"
#include "scan_utils.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/CXXInheritance.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/PrettyPrinter.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Type.h>
#include <clang/Basic/FileEntry.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Lexer.h>
#include <clang/Sema/Lookup.h>
#include <clang/Sema/Sema.h>
#include <filesystem>
#include <fmt/format.h>
#include <fstream>
#include <iterator>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/ADT/StringRef.h>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace clang;
using namespace clang::ast_matchers;

namespace gentest::codegen {
namespace {
using gentest::codegen::scan::named_module_name_from_source_file;

using ParamPassStyle = MockParamInfo::PassStyle;
using MethodCvQual   = MockMethodCvQualifier;
using MethodRefQual  = MockMethodRefQualifier;

[[nodiscard]] bool is_supported_access(AccessSpecifier access) {
    return access == AS_public || access == AS_protected || access == AS_none;
}

// Mock specializations are emitted inside namespace gentest, so every
// namespace-scope name in a generated signature must be globally qualified.
[[nodiscard]] std::string print_type(const QualType &qt, const ASTContext &ctx) {
    return print_mock_type(qt, ctx, MockTypeSpelling::Canonical);
}

[[nodiscard]] std::string print_type_as_written(const QualType &qt, const ASTContext &ctx) {
    return print_mock_type(qt, ctx, MockTypeSpelling::AsWritten);
}

// True when `type` is a pointer, reference or member pointer (possibly
// nested) to a function or array. Such a return type cannot be written in
// front of a function name, nor composed into `R(Args)` or `R (C::*)(Args)`,
// because its declarator wraps the name: `void (*get())(int)`.
[[nodiscard]] bool return_type_wraps_declarator(QualType type, const ASTContext &ctx) {
    type          = ctx.getCanonicalType(type);
    bool indirect = false;
    while (true) {
        const Type *node = type.getTypePtr();
        if (const auto *pointer = node->getAs<PointerType>()) {
            type = pointer->getPointeeType();
        } else if (const auto *reference = node->getAs<ReferenceType>()) {
            type = reference->getPointeeType();
        } else if (const auto *member_pointer = node->getAs<MemberPointerType>()) {
            type = member_pointer->getPointeeType();
        } else {
            return indirect && (node->isFunctionType() || node->isArrayType());
        }
        indirect = true;
    }
}

// Return types are emitted before the method name and composed into
// function, member-pointer and expectation types. Types whose declarator
// would wrap the name are spelled through `::std::type_identity_t`, which
// composes everywhere. Parameters must not use this wrapper because it would
// block template argument deduction in member function templates.
[[nodiscard]] std::string print_return_type(QualType type, const ASTContext &ctx, bool is_template) {
    std::string text = is_template ? print_type_as_written(type, ctx) : print_type(type, ctx);
    if (return_type_wraps_declarator(type, ctx)) {
        text = fmt::format("::std::type_identity_t<{}>", text);
    }
    return text;
}

[[nodiscard]] std::string print_template_parameter_decl(const NamedDecl &param, std::string_view fallback_name, const ASTContext &ctx);

[[nodiscard]] std::string print_template_parameter_list(const TemplateParameterList &params, const std::vector<TemplateParamInfo> &infos,
                                                        const ASTContext &ctx) {
    std::string result = "template <";
    for (unsigned i = 0; i < params.size(); ++i) {
        if (i != 0) {
            result += ", ";
        }
        const auto *param         = params.getParam(i);
        const auto  fallback_name = i < infos.size() ? infos[i].name : std::string{};
        result += print_template_parameter_decl(*param, fallback_name, ctx);
    }
    result += '>';
    return result;
}

[[nodiscard]] std::string print_template_template_parameter_decl(const TemplateTemplateParmDecl &param, std::string_view fallback_name,
                                                                 const ASTContext &ctx) {
    std::string text = print_template_parameter_list(*param.getTemplateParameters(), {}, ctx);
    text += ' ';
    text += param.wasDeclaredWithTypename() ? "typename" : "class";
    if (param.isParameterPack()) {
        text += "...";
    }

    const std::string name = !param.getNameAsString().empty() ? param.getNameAsString() : std::string(fallback_name);
    if (!name.empty()) {
        text.push_back(' ');
        text += name;
    }

    if (param.hasDefaultArgument()) {
        text += " = ";
        text += print_mock_template_argument(param.getDefaultArgument().getArgument(), ctx);
    }
    return text;
}

// The name that generated code uses for `param`.
[[nodiscard]] std::string template_parameter_name(const NamedDecl &param, std::string_view fallback_name) {
    // Clang gives the parameter of `void f(auto)` a name such as `auto:1`.
    return param.getNameAsString().empty() || param.isImplicit() ? std::string(fallback_name) : param.getNameAsString();
}

// True when the mock can repeat the constraint of `template <Concept<Args> T>`.
[[nodiscard]] bool can_print_type_constraint(const TemplateTypeParmDecl &param, const ASTContext &ctx) {
    const auto *constraint = param.getTypeConstraint();
    const auto *arguments  = constraint != nullptr ? constraint->getTemplateArgsAsWritten() : nullptr;
    if (arguments == nullptr) {
        return constraint != nullptr;
    }

    // Clang does not substitute the arguments together with the class template,
    // so they can still name its parameters.
    const auto *function = llvm::dyn_cast<FunctionDecl>(param.getDeclContext());
    const auto *templ    = function != nullptr ? function->getDescribedFunctionTemplate() : nullptr;
    return (templ == nullptr || templ->getInstantiatedFromMemberTemplate() == nullptr) &&
           std::ranges::all_of(arguments->arguments(), [&](const TemplateArgumentLoc &argument) {
               return argument.getArgument().getKind() != TemplateArgument::Type ||
                      can_print_mock_type(argument.getArgument().getAsType(), ctx, MockTypeSpelling::AsWritten, false);
           });
}

[[nodiscard]] std::string print_template_parameter_decl(const NamedDecl &param, std::string_view fallback_name, const ASTContext &ctx) {
    if (const auto *ttp = llvm::dyn_cast<TemplateTemplateParmDecl>(&param)) {
        return print_template_template_parameter_decl(*ttp, fallback_name, ctx);
    }

    const std::string name = template_parameter_name(param, fallback_name);
    std::string       text;
    if (const auto *nttp = llvm::dyn_cast<NonTypeTemplateParmDecl>(&param)) {
        // Print the parameter type with the shared printer so namespace-scope
        // names are globally qualified, placing the name inside the declarator.
        const bool is_pack = nttp->isParameterPack() && !nttp->getType()->getAs<PackExpansionType>();
        text               = print_mock_type(nttp->getType(), ctx, MockTypeSpelling::AsWritten, (is_pack ? "..." : "") + name);
        if (nttp->hasDefaultArgument()) {
            text += " = ";
            text += print_mock_template_argument(nttp->getDefaultArgument().getArgument(), ctx);
        }
        return text;
    }

    const auto &type_param = llvm::cast<TemplateTypeParmDecl>(param);
    if (can_print_type_constraint(type_param, ctx)) {
        text = print_mock_type_constraint(*type_param.getTypeConstraint(), ctx);
    } else {
        text = type_param.wasDeclaredWithTypename() ? "typename" : "class";
    }
    text += type_param.isParameterPack() ? "..." : "";
    text += name.empty() ? "" : " " + name;
    if (type_param.hasDefaultArgument()) {
        text += " = ";
        text += print_mock_template_argument(type_param.getDefaultArgument().getArgument(), ctx);
    }
    return text;
}

[[nodiscard]] TemplateParamInfo build_template_param_info(const NamedDecl &param, std::string_view fallback_name) {
    TemplateParamInfo info{};
    info.name = template_parameter_name(param, fallback_name);
    if (const auto *ttp = llvm::dyn_cast<TemplateTypeParmDecl>(&param)) {
        info.kind    = TemplateParamKind::Type;
        info.is_pack = ttp->isParameterPack();
    } else if (const auto *nttp = llvm::dyn_cast<NonTypeTemplateParmDecl>(&param)) {
        info.kind    = TemplateParamKind::Value;
        info.is_pack = nttp->isParameterPack();
    } else {
        info.kind    = TemplateParamKind::Template;
        info.is_pack = llvm::cast<TemplateTemplateParmDecl>(&param)->isParameterPack();
    }
    info.usage_spelling = info.name;
    if (info.is_pack) {
        info.usage_spelling += "...";
    }
    return info;
}

[[nodiscard]] std::string trim_leading_global_qualifier(std::string value) {
    if (value.starts_with("::")) {
        value.erase(0, 2);
    }
    return value;
}

[[nodiscard]] MethodRefQual ref_qualifier_kind(RefQualifierKind kind) {
    switch (kind) {
    case RQ_LValue: return MethodRefQual::LValue;
    case RQ_RValue: return MethodRefQual::RValue;
    case RQ_None: break;
    }
    return MethodRefQual::None;
}

[[nodiscard]] ParamPassStyle classify_param_pass_style(const ParmVarDecl &param) {
    const QualType type = param.getType();
    if (type->isLValueReferenceType()) {
        return ParamPassStyle::LValueRef;
    }
    if (type->isRValueReferenceType()) {
        const QualType pointee     = type->getPointeeType();
        const bool     unqualified = !pointee.isConstQualified() && !pointee.isVolatileQualified();
        if (unqualified) {
            if (pointee->getAs<TemplateTypeParmType>() != nullptr || pointee->getAs<SubstTemplateTypeParmType>() != nullptr) {
                return ParamPassStyle::ForwardingRef;
            }
            if (const auto *auto_type = pointee->getAs<AutoType>()) {
                if (!auto_type->isDecltypeAuto()) {
                    return ParamPassStyle::ForwardingRef;
                }
            }
        }
        return ParamPassStyle::RValueRef;
    }
    return ParamPassStyle::Value;
}

// Top-level qualifiers (`const int`, `int *__restrict`) are not part of the
// function type. The mock drops them, because dispatch moves by-value arguments
// into an expectation that is typed on the function's own parameter types.
[[nodiscard]] QualType without_top_level_qualifiers(QualType type, const ASTContext &ctx) {
    if (const auto *expansion = type->getAs<PackExpansionType>()) {
        const QualType pattern = expansion->getPattern().getUnqualifiedType();
        return const_cast<ASTContext &>(ctx).getPackExpansionType(pattern, expansion->getNumExpansions());
    }
    return type.getUnqualifiedType();
}

[[nodiscard]] MockParamInfo build_param_info(const ParmVarDecl &param, const ASTContext &ctx, bool is_template, std::string name) {
    MockParamInfo  info;
    const auto     spelling = is_template ? MockTypeSpelling::AsWritten : MockTypeSpelling::Canonical;
    const QualType type     = without_top_level_qualifiers(param.getType(), ctx);
    info.type               = print_mock_type(type, ctx, spelling);
    info.pass_style         = classify_param_pass_style(param);
    info.name               = std::move(name);
    // The name belongs inside the declarator for pointers and references to
    // functions or arrays: `void (*cb)(int)`, `const int (&values)[3]`.
    info.declaration = print_mock_type(type, ctx, spelling, info.name);
    return info;
}

// Names for the parameters of the mocked function. Clang gives every parameter
// that a pack of a class template expands to the name of the pack.
[[nodiscard]] std::vector<std::string> parameter_names(const FunctionDecl &function) {
    std::vector<std::string> names;
    const auto              *templ   = function.getDescribedFunctionTemplate();
    const auto               is_used = [&](const std::string &name) {
        const auto has_name = [&](const NamedDecl *decl) { return decl->getNameAsString() == name; };
        return std::ranges::find(names, name) != names.end() || std::ranges::any_of(function.parameters(), has_name) ||
               (templ != nullptr && std::ranges::any_of(*templ->getTemplateParameters(), has_name));
    };
    for (const auto *param : function.parameters()) {
        std::string name = param->getNameAsString();
        if (name.empty() || std::ranges::find(names, name) != names.end()) {
            const std::string prefix = name.empty() ? "arg" : name;
            std::size_t       suffix = names.size();
            do {
                name = fmt::format("{}{}", prefix, suffix++);
            } while (is_used(name));
        }
        names.push_back(std::move(name));
    }
    return names;
}

struct CallableTemplateInfo {
    std::string                    prefix;
    std::vector<TemplateParamInfo> params;
    // The function has constraints that the prefix does not repeat.
    bool is_constrained = false;
};

[[nodiscard]] bool has_trailing_requires_clause(const FunctionDecl &function) {
    return static_cast<bool>(function.getTrailingRequiresClause());
}

[[nodiscard]] CallableTemplateInfo capture_callable_template_info(const FunctionDecl &function, const ASTContext &ctx) {
    CallableTemplateInfo info;
    const auto          *templ = function.getDescribedFunctionTemplate();
    if (templ == nullptr) {
        return info;
    }

    const auto &template_params = *templ->getTemplateParameters();
    info.is_constrained         = template_params.getRequiresClause() != nullptr || has_trailing_requires_clause(function);
    unsigned template_index     = 0;
    for (const auto *param : template_params) {
        info.params.push_back(build_template_param_info(*param, mock_template_parameter_name(template_index++)));
        const auto *type_param = llvm::dyn_cast<TemplateTypeParmDecl>(param);
        if (type_param != nullptr && type_param->hasTypeConstraint() && !can_print_type_constraint(*type_param, ctx)) {
            info.is_constrained = true;
        }
    }
    info.prefix = print_template_parameter_list(template_params, info.params, ctx);
    return info;
}

struct CallableParameters {
    std::vector<MockParamInfo> infos;
    // The last parameter whose default argument the mock cannot repeat.
    const ParmVarDecl *without_default = nullptr;
};

[[nodiscard]] CallableParameters capture_callable_parameters(const FunctionDecl &function, const ASTContext &ctx, Sema *sema,
                                                             bool derives_from_target) {
    CallableParameters parameters;
    parameters.infos.reserve(function.getNumParams());

    const bool is_template = function.getDescribedFunctionTemplate() != nullptr;
    auto       names       = parameter_names(function);
    for (const auto *param : function.parameters()) {
        auto &info = parameters.infos.emplace_back(build_param_info(*param, ctx, is_template, std::move(names[parameters.infos.size()])));
        if (!param->hasDefaultArg()) {
            continue;
        }

        if (auto text = print_mock_default_argument(*param, ctx, derives_from_target, sema)) {
            info.default_arg = std::move(*text);
            continue;
        }

        // A parameter with a default argument cannot precede one without.
        parameters.without_default = param;
        for (auto &earlier : parameters.infos) {
            earlier.default_arg.clear();
        }
    }
    return parameters;
}

[[nodiscard]] std::string method_sort_key(const MockMethodInfo &method) {
    std::string key;
    key.reserve(method.qualified_name.size() + method.return_type.size() + method.parameters.size() * 32 + 32);
    key += method.qualified_name;
    key += '\0';
    key += method.return_type;
    key += '\0';
    for (const auto &param : method.parameters) {
        key += param.type;
        key += '\0';
    }
    key += method.is_static ? 'S' : 's';
    key += method.is_virtual ? 'V' : 'v';
    key += method.is_pure_virtual ? 'P' : 'p';
    key += method.is_final ? 'F' : 'f';
    key += method.is_variadic ? 'A' : 'a';
    key += method.is_overloaded_operator ? 'O' : 'o';
    key += method.is_conversion_operator ? 'C' : 'c';
    key += static_cast<char>('0' + static_cast<int>(method.qualifiers.cv));
    key += static_cast<char>('0' + static_cast<int>(method.qualifiers.ref));
    key += method.qualifiers.is_noexcept ? 'N' : 'n';
    return key;
}

// Identifies the methods that one member function of the mock overrides. The
// exception specification never takes part in overloading, and the return type
// only does for member templates.
[[nodiscard]] std::string method_signature_key(const MockMethodInfo &method) {
    std::string key;
    key.reserve(method.method_name.size() + method.parameters.size() * 32 + 32);
    key += method.method_name;
    key += '\0';
    for (const auto &param : method.parameters) {
        key += param.type;
        key += '\0';
    }
    key += static_cast<char>('0' + static_cast<int>(method.qualifiers.cv));
    key += static_cast<char>('0' + static_cast<int>(method.qualifiers.ref));
    key += method.template_prefix;
    key += '\0';
    if (!method.template_prefix.empty()) {
        key += method.return_type;
    }
    return key;
}

[[nodiscard]] QualType strip_array_type(QualType type, const ASTContext &ctx) {
    while (const auto *array_type = ctx.getAsArrayType(type)) {
        type = array_type->getElementType();
    }
    return type;
}

// False for a member such as `void f() requires std::integral<T>` when the
// arguments of the class template do not satisfy the constraint. Such a member
// can be neither called nor named.
[[nodiscard]] bool satisfies_constraints(const FunctionDecl &function, Sema *sema) {
    if (!has_trailing_requires_clause(function) || function.getDescribedFunctionTemplate() != nullptr || sema == nullptr) {
        return true;
    }
    ConstraintSatisfaction satisfaction;
    return !sema->CheckFunctionConstraints(&function, satisfaction, function.getLocation()) && satisfaction.IsSatisfied;
}

[[nodiscard]] bool is_accessible_ctor_callable_without_args(const CXXConstructorDecl &ctor, Sema *sema) {
    if (ctor.isCopyConstructor() || ctor.isMoveConstructor() || ctor.isDeleted() || !is_supported_access(ctor.getAccess()) ||
        !satisfies_constraints(ctor, sema)) {
        return false;
    }
    for (const auto *param : ctor.parameters()) {
        if (param == nullptr || !param->hasDefaultArg()) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool is_zero_param_default_ctor(const CXXConstructorDecl &ctor) {
    return ctor.isDefaultConstructor() && ctor.getNumParams() == 0;
}

[[nodiscard]] bool has_accessible_non_zero_param_ctor_callable_without_args(const CXXRecordDecl &record, Sema *sema) {
    for (const auto *ctor : record.ctors()) {
        if (ctor != nullptr && ctor->getNumParams() != 0 && is_accessible_ctor_callable_without_args(*ctor, sema)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] const CXXConstructorDecl *single_accessible_ctor_callable_without_args(const CXXRecordDecl &record, Sema *sema) {
    const CXXConstructorDecl *match = nullptr;
    for (const auto *ctor : record.ctors()) {
        if (ctor == nullptr || !is_accessible_ctor_callable_without_args(*ctor, sema)) {
            continue;
        }
        if (match != nullptr) {
            return nullptr;
        }
        match = ctor;
    }
    return match;
}

enum class DefaultCtorMode {
    DefaultInitializable,
    ConstDefaultInitializable,
};

struct DefaultCtorVisitState {
    Sema                                        *sema;
    llvm::SmallPtrSet<const CXXRecordDecl *, 16> default_initializable;
    llvm::SmallPtrSet<const CXXRecordDecl *, 16> const_default_initializable;

    [[nodiscard]] bool enter(const CXXRecordDecl *record, DefaultCtorMode mode) {
        auto &set = mode == DefaultCtorMode::ConstDefaultInitializable ? const_default_initializable : default_initializable;
        return set.insert(record).second;
    }
};

[[nodiscard]] bool has_accessible_default_ctor_impl(const CXXRecordDecl &record, const ASTContext &ctx, DefaultCtorVisitState &visited,
                                                    DefaultCtorMode mode);

[[nodiscard]] bool has_default_initializable_subobjects(const CXXRecordDecl &record, const ASTContext &ctx, DefaultCtorVisitState &visited,
                                                        DefaultCtorMode mode) {
    for (const auto &base : record.bases()) {
        const auto *base_record = base.getType()->getAsCXXRecordDecl();
        if (base_record == nullptr) {
            continue;
        }
        if (!has_accessible_default_ctor_impl(*base_record, ctx, visited, mode)) {
            return false;
        }
    }

    for (const auto *field : record.fields()) {
        if (field == nullptr || field->hasInClassInitializer()) {
            continue;
        }

        QualType   field_type     = strip_array_type(field->getType(), ctx);
        const bool field_is_const = field_type.isConstQualified();
        if (field_type->isReferenceType()) {
            return false;
        }
        const bool const_default_context = mode == DefaultCtorMode::ConstDefaultInitializable || field_is_const;
        if (const_default_context && !field_type->isRecordType()) {
            return false;
        }

        const auto           *field_record = field_type->getAsCXXRecordDecl();
        const DefaultCtorMode field_mode =
            const_default_context ? DefaultCtorMode::ConstDefaultInitializable : DefaultCtorMode::DefaultInitializable;
        if (field_record != nullptr && !has_accessible_default_ctor_impl(*field_record, ctx, visited, field_mode)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool has_accessible_default_ctor_impl(const CXXRecordDecl &record, const ASTContext &ctx, DefaultCtorVisitState &visited,
                                                    DefaultCtorMode mode) {
    if (!record.hasDefinition())
        return false;
    const auto *definition = record.getDefinition();
    if (definition == nullptr) {
        return false;
    }
    const auto *canonical = definition->getCanonicalDecl();
    if (!visited.enter(canonical, mode)) {
        return true;
    }
    if (const auto *ctor = single_accessible_ctor_callable_without_args(*definition, visited.sema)) {
        if (mode == DefaultCtorMode::DefaultInitializable || ctor->isUserProvided()) {
            return true;
        }
        return has_default_initializable_subobjects(*definition, ctx, visited, mode);
    }
    if (!definition->hasUserDeclaredConstructor()) {
        return has_default_initializable_subobjects(*definition, ctx, visited, mode);
    }
    return false;
}

[[nodiscard]] bool has_accessible_default_ctor(const CXXRecordDecl &record, const ASTContext &ctx, Sema *sema) {
    DefaultCtorVisitState visited{.sema = sema, .default_initializable = {}, .const_default_initializable = {}};
    if (!has_accessible_default_ctor_impl(record, ctx, visited, DefaultCtorMode::DefaultInitializable)) {
        return false;
    }
    const auto *definition = record.getDefinition();
    return definition != nullptr && !has_accessible_non_zero_param_ctor_callable_without_args(*definition, sema) &&
           (!definition->hasUserDeclaredConstructor() || std::ranges::any_of(definition->ctors(), [&](const CXXConstructorDecl *ctor) {
               return ctor != nullptr && is_zero_param_default_ctor(*ctor) && is_accessible_ctor_callable_without_args(*ctor, sema);
           }));
}

// True when a call with the first `count` arguments of `ctor` matches `other`
// just as well.
[[nodiscard]] bool accepts_same_arguments(const CXXConstructorDecl &other, const CXXConstructorDecl &ctor, unsigned count,
                                          const ASTContext &ctx) {
    if (other.getNumParams() < count || other.getMinRequiredArguments() > count) {
        return false;
    }
    for (unsigned i = 0; i < count; ++i) {
        const QualType lhs = other.getParamDecl(i)->getType().getNonReferenceType();
        const QualType rhs = ctor.getParamDecl(i)->getType().getNonReferenceType();
        if (!ctx.hasSameUnqualifiedType(lhs, rhs)) {
            return false;
        }
    }
    return true;
}

// Exception specification of a captured function, as far as the mock needs it.
struct ExceptionSpecResult {
    bool is_noexcept = false;
    // True when Sema could not resolve a deferred specification; it has
    // already emitted a diagnostic.
    bool failed = false;
};

[[nodiscard]] ExceptionSpecResult resolve_noexcept(const FunctionDecl &function, Sema *sema, SourceLocation use_loc) {
    // Avoid FunctionProtoType::isNothrow()/canThrow() here: we observed SIGILL
    // in Clang 21 when querying canThrow() for some constructors (special
    // members with unresolved exception specs). For mocking, we only need the
    // *declared* "nothrow-ness" to reproduce the signature.
    const auto *proto = function.getType()->getAs<FunctionProtoType>();
    if (proto == nullptr) {
        return {};
    }
    // Members of an implicitly instantiated class template specialization keep
    // EST_Uninstantiated (and implicit special members EST_Unevaluated) until
    // something needs them; `noexcept(B)` would otherwise be read as
    // potentially throwing and dropped from the override. Let Sema instantiate
    // or evaluate the specification exactly as the compiler will when it
    // checks the generated override.
    if (isUnresolvedExceptionSpec(proto->getExceptionSpecType()) && sema != nullptr) {
        const SourceLocation loc = use_loc.isValid() ? use_loc : function.getLocation();
        proto                    = sema->ResolveExceptionSpec(loc, proto);
        if (proto == nullptr) {
            return {.is_noexcept = false, .failed = true};
        }
    }
    switch (proto->getExceptionSpecType()) {
    case EST_DynamicNone: // throw()
    case EST_NoThrow:     // MS __declspec(nothrow)
    case EST_BasicNoexcept:
    case EST_NoexceptTrue: return {.is_noexcept = true};
    default: return {};
    }
}

[[nodiscard]] MethodCvQual cv_qualifier_kind(const CXXMethodDecl &method) {
    if (method.isConst() && method.isVolatile()) {
        return MethodCvQual::ConstVolatile;
    }
    if (method.isConst()) {
        return MethodCvQual::Const;
    }
    if (method.isVolatile()) {
        return MethodCvQual::Volatile;
    }
    return MethodCvQual::None;
}

[[nodiscard]] MockMethodQualifiers capture_method_qualifiers(const CXXMethodDecl &method, bool is_noexcept) {
    return MockMethodQualifiers{
        .cv          = cv_qualifier_kind(method),
        .ref         = ref_qualifier_kind(method.getRefQualifier()),
        .is_noexcept = is_noexcept,
    };
}

[[nodiscard]] bool can_print_mock_signature(const FunctionDecl &function, const ASTContext &ctx, bool derives_from_target) {
    const auto spelling = function.getDescribedFunctionTemplate() != nullptr ? MockTypeSpelling::AsWritten : MockTypeSpelling::Canonical;
    return can_print_mock_type(function.getReturnType(), ctx, spelling, derives_from_target) &&
           std::ranges::all_of(function.parameters(), [&](const ParmVarDecl *param) {
               return can_print_mock_type(param->getType(), ctx, spelling, derives_from_target);
           });
}

// Clang treats the dependent `auto` of a template as deduced.
[[nodiscard]] bool has_undeduced_return_type(const FunctionDecl &function) {
    const auto *deduced = function.getReturnType()->getContainedDeducedType();
    return deduced != nullptr && (deduced->getDeducedType().isNull() || deduced->isDependentType());
}

// Finds a return type such as `decltype(value + 1)`, which only the method
// itself can spell.
class ParameterDependentTypeFinder : public RecursiveASTVisitor<ParameterDependentTypeFinder> {
  public:
    // RecursiveASTVisitor dispatch requires these exact callback names.
    // NOLINTBEGIN(bugprone-derived-method-shadowing-base-method)
    bool VisitDecltypeType(DecltypeType *type) { return !(found_ = found_ || type->isDependentType()); }
    bool VisitDeclRefExpr(DeclRefExpr *expr) { return !(found_ = found_ || llvm::isa<ParmVarDecl>(expr->getDecl())); }
    bool VisitCXXThisExpr(CXXThisExpr * /*expr*/) { return !(found_ = true); }
    // NOLINTEND(bugprone-derived-method-shadowing-base-method)

    [[nodiscard]] bool found_in(QualType type) {
        TraverseType(type);
        return found_;
    }

  private:
    bool found_ = false;
};

// The return type of the member template `method` as the type of a call to the
// member of the target.
[[nodiscard]] std::string print_call_type(const MockMethodInfo &method, std::string_view target) {
    std::string arguments;
    for (const auto &param : method.parameters) {
        llvm::StringRef type    = param.type;
        const bool      is_pack = type.consume_back("...");
        arguments += fmt::format("{}::gentest::detail::mocking::declval<{}>(){}", arguments.empty() ? "" : ", ", type.rtrim().str(),
                                 is_pack ? "..." : "");
    }
    std::string template_arguments;
    for (const auto &param : method.template_params) {
        template_arguments += template_arguments.empty() ? "" : ", ";
        template_arguments += param.usage_spelling;
    }
    return fmt::format("decltype(::gentest::detail::mocking::declval<{}{}{}>().template {}{}<{}>({}))",
                       method.qualifiers.cv == MethodCvQual::Const ? "const " : "", target,
                       method.qualifiers.ref == MethodRefQual::RValue ? "" : " &", method.method_name,
                       method.is_overloaded_operator ? " " : "", template_arguments, arguments);
}

// Access to an inherited method through `target`. A protected or private base
// restricts it, and a using-declaration can change it.
[[nodiscard]] AccessSpecifier access_through_target(const CXXRecordDecl &target, const CXXMethodDecl &method, Sema *sema) {
    if (method.getParent()->getCanonicalDecl() == target.getCanonicalDecl()) {
        return method.getAccess();
    }
    if (sema != nullptr) {
        LookupResult lookup(*sema, method.getDeclName(), method.getLocation(), Sema::LookupMemberName);
        lookup.suppressDiagnostics();
        sema->LookupQualifiedName(lookup, const_cast<CXXRecordDecl *>(&target));
        for (auto found = lookup.begin(); !lookup.isAmbiguous() && found != lookup.end(); ++found) {
            if ((*found)->getUnderlyingDecl()->getCanonicalDecl() == method.getCanonicalDecl()) {
                return found.getAccess() == AS_none ? AS_private : found.getAccess();
            }
        }
    }

    // The target hides the name.
    CXXBasePaths paths;
    if (method.getAccess() == AS_private || !target.isDerivedFrom(method.getParent(), paths)) {
        return method.getAccess();
    }
    AccessSpecifier best = AS_none;
    for (const auto &path : paths) {
        best = std::min(best, path.Access);
    }
    return best == AS_none ? AS_private : std::max(best, method.getAccess());
}

// Describes a virtual method by the class that declares it. Naming it through
// the target fails when the target hides the name or inherits it twice. The
// class can also be invisible in `module_unit`, the unit that receives the mock.
[[nodiscard]] MockMethodDeclarationInfo inherited_declaration(const CXXMethodDecl &method, const ASTContext &ctx, bool is_noexcept,
                                                              const Module *module_unit) {
    MockMethodDeclarationInfo info;
    if (can_name_in_mock(*method.getParent(), ctx, false, module_unit)) {
        info.declaring_class = print_type(method.getThisType()->getPointeeType().getUnqualifiedType(), ctx);
    }
    info.return_type  = print_return_type(method.getReturnType(), ctx, false);
    info.is_protected = method.getAccess() == AS_protected;
    info.is_noexcept  = is_noexcept;
    return info;
}

// The compiler rejects a name with the attribute `unavailable`, and warns about
// one that needs a newer Apple system than the build supports.
[[nodiscard]] bool is_unavailable(const CXXMethodDecl &method) {
    const auto availability = method.getAvailability();
    return availability == AR_Unavailable || availability == AR_NotYetIntroduced;
}

// True when `derived` is a covariant replacement for the class pointer or
// reference `base`.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
[[nodiscard]] bool returns_derived_class(QualType derived, QualType base) {
    const auto *derived_record = derived->getPointeeCXXRecordDecl();
    const auto *base_record    = base->getPointeeCXXRecordDecl();
    return derived_record != nullptr && base_record != nullptr && derived_record->hasDefinition() &&
           derived_record->isDerivedFrom(base_record);
}

[[nodiscard]] std::string unsupported_native_mock_method_reason(const CXXMethodDecl &method) {
    if (method.isPureVirtual() && (method.isCopyAssignmentOperator() || method.isMoveAssignmentOperator())) {
        return fmt::format("gentest::mock does not support pure virtual assignment operators: {}", method.getQualifiedNameAsString());
    }
    if (llvm::isa<CXXConversionDecl>(method)) {
        return fmt::format("gentest::mock does not support conversion operators: {}", method.getQualifiedNameAsString());
    }
    if (method.isVariadic()) {
        return fmt::format("gentest::mock does not support C-style variadic methods: {}", method.getQualifiedNameAsString());
    }
    const MethodCvQual cv = cv_qualifier_kind(method);
    if (cv == MethodCvQual::Volatile || cv == MethodCvQual::ConstVolatile) {
        return fmt::format("gentest::mock does not support volatile-qualified methods: {}", method.getQualifiedNameAsString());
    }
    return {};
}

[[nodiscard]] bool has_case_insensitive_suffix(std::string_view path, std::string_view suffix) {
    if (path.size() < suffix.size()) {
        return false;
    }
    const std::size_t start = path.size() - suffix.size();
    for (std::size_t i = 0; i < suffix.size(); ++i) {
        const auto lhs = static_cast<unsigned char>(path[start + i]);
        const auto rhs = static_cast<unsigned char>(suffix[i]);
        if (std::tolower(lhs) != std::tolower(rhs)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool looks_like_source_or_module_interface(std::string_view path) {
    // Reject known source/module-interface extensions. Anything else is treated
    // as header-like so nonstandard header names are still supported.
    static constexpr std::array<std::string_view, 15> kRejectedExtensions = {
        ".c", ".cc", ".cp", ".cpp", ".cxx", ".c++", ".m", ".mm", ".cu", ".cppm", ".ccm", ".cxxm", ".c++m", ".ixx", ".mxx",
    };
    for (const auto suffix : kRejectedExtensions) {
        if (has_case_insensitive_suffix(path, suffix)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] std::optional<std::string> named_module_name_from_file(std::string_view path);

[[nodiscard]] bool file_declares_named_module(std::string_view path) { return named_module_name_from_file(path).has_value(); }

[[nodiscard]] std::optional<std::string> named_module_name_from_file(std::string_view path) {
    if (path.empty()) {
        return std::nullopt;
    }
    return named_module_name_from_source_file(std::filesystem::path{std::string(path)});
}

template <typename DeclT> [[nodiscard]] bool is_in_named_module_compat(const DeclT &decl) {
    if constexpr (requires { decl.isInNamedModule(); }) {
        return decl.isInNamedModule();
    } else {
        return false;
    }
}

// The primary interface name of the named module a declaration is attached to, or empty.
template <typename DeclT> [[nodiscard]] std::string owning_named_module_name_compat(const DeclT &decl) {
    if constexpr (requires { decl.getTopLevelOwningNamedModule()->getPrimaryModuleInterfaceName(); }) {
        if (const auto *owner = decl.getTopLevelOwningNamedModule(); owner != nullptr) {
            return owner->getPrimaryModuleInterfaceName().str();
        }
    }
    return {};
}

template <typename DeclT> [[nodiscard]] bool is_from_header_unit_compat(const DeclT &decl) {
    if constexpr (requires { decl.isFromHeaderUnit(); }) {
        return decl.isFromHeaderUnit();
    } else {
        return false;
    }
}

[[nodiscard]] std::string resolve_definition_file(const SourceManager &sm, SourceLocation loc) {
    const SourceLocation file_loc = sm.getFileLoc(loc);
    std::string          resolved;

    if (file_loc.isValid()) {
        const FileID file_id = sm.getFileID(file_loc);
        if (const auto entry_ref = sm.getFileEntryRefForID(file_id)) {
            // Preserve the path spelling visible to the compilation rather than
            // canonicalizing through the host filesystem. This matches the
            // wrapper/source include handling in emit.cpp and avoids leaking
            // sandbox-host realpaths through symlinked source trees.
            resolved = entry_ref->getName().str();
        }
    }
    if (resolved.empty()) {
        resolved = sm.getFilename(file_loc).str();
    }
    if (resolved.empty()) {
        return resolved;
    }
    return std::filesystem::path{resolved}.lexically_normal().generic_string();
}

[[nodiscard]] std::optional<std::size_t> location_offset_in_file(const SourceManager &sm, SourceLocation loc) {
    const SourceLocation file_loc = sm.getFileLoc(loc);
    if (file_loc.isInvalid()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(sm.getFileOffset(file_loc));
}

[[nodiscard]] std::optional<std::size_t> location_after_token_offset(const SourceManager &sm, const LangOptions &lang_opts,
                                                                     SourceLocation loc) {
    const SourceLocation after = Lexer::getLocForEndOfToken(sm.getFileLoc(loc), 0, sm, lang_opts);
    if (after.isInvalid()) {
        return std::nullopt;
    }
    return location_offset_in_file(sm, after);
}

[[nodiscard]] std::optional<std::size_t> find_attachment_insertion_offset(const CXXRecordDecl &record, const ASTContext &ctx,
                                                                          const SourceManager &sm) {
    const LangOptions &lang_opts = ctx.getLangOpts();

    if (const SourceLocation after_semi = Lexer::findLocationAfterToken(sm.getFileLoc(record.getEndLoc()), tok::semi, sm, lang_opts, true);
        after_semi.isValid()) {
        return location_offset_in_file(sm, after_semi);
    }

    return location_after_token_offset(sm, lang_opts, record.getEndLoc());
}

[[nodiscard]] std::string namespace_reopen_prefix(const NamespaceDecl &ns, const ASTContext &ctx, const SourceManager &sm) {
    const SourceLocation begin  = sm.getFileLoc(ns.getBeginLoc());
    const SourceLocation rbrace = sm.getFileLoc(ns.getRBraceLoc());
    if (begin.isInvalid() || rbrace.isInvalid()) {
        return {};
    }

    const auto text      = Lexer::getSourceText(CharSourceRange::getCharRange(begin, rbrace), sm, ctx.getLangOpts()).str();
    const auto brace_pos = text.find('{');
    if (brace_pos == std::string::npos) {
        return {};
    }
    return llvm::StringRef(text).substr(0, brace_pos).rtrim().str();
}

[[nodiscard]] std::vector<MockNamespaceScopeInfo> collect_attachment_namespace_chain(const CXXRecordDecl &record, const ASTContext &ctx,
                                                                                     const SourceManager &sm) {
    std::vector<MockNamespaceScopeInfo> chain;
    std::vector<const NamespaceDecl *>  namespace_decls;

    const DeclContext *decl_ctx = record.getDeclContext();
    while (decl_ctx != nullptr) {
        const auto *ns = llvm::dyn_cast<NamespaceDecl>(decl_ctx);
        if (ns != nullptr && !ns->isAnonymousNamespace()) {
            namespace_decls.push_back(ns);
        }
        decl_ctx = decl_ctx->getParent();
    }

    std::ranges::reverse(namespace_decls);

    std::size_t                current_group = 0;
    std::optional<std::size_t> current_group_end_offset;
    for (const auto *ns : namespace_decls) {
        const std::string reopen_prefix = namespace_reopen_prefix(*ns, ctx, sm);
        const bool        is_shorthand_nested_namespace =
            !chain.empty() && !reopen_prefix.empty() && reopen_prefix.find("namespace") == std::string::npos;
        const std::optional<std::size_t> end_offset = location_offset_in_file(sm, ns->getRBraceLoc());
        bool                             new_group  = false;
        if (!is_shorthand_nested_namespace &&
            (!current_group_end_offset.has_value() || !end_offset.has_value() || *current_group_end_offset != *end_offset)) {
            ++current_group;
            current_group_end_offset = end_offset;
            new_group                = true;
        }

        chain.push_back(MockNamespaceScopeInfo{
            .name                = ns->getNameAsString(),
            .is_inline           = ns->isInline(),
            .is_exported         = llvm::isa<ExportDecl>(ns->getLexicalDeclContext()),
            .lexical_close_group = current_group,
            .reopen_prefix       = new_group ? reopen_prefix : std::string{},
        });
    }

    return chain;
}

[[nodiscard]] std::optional<std::string> find_non_namespace_attachment_scope(const CXXRecordDecl &record) {
    const DeclContext *decl_ctx = record.getDeclContext();
    while (decl_ctx != nullptr) {
        if (const auto *parent_record = llvm::dyn_cast<CXXRecordDecl>(decl_ctx)) {
            std::string scope_name = parent_record->getQualifiedNameAsString();
            if (scope_name.empty()) {
                scope_name = "<unnamed-record-scope>";
            }
            return scope_name;
        }
        decl_ctx = decl_ctx->getParent();
    }
    return std::nullopt;
}

[[nodiscard]] const CXXRecordDecl *resolve_mock_target_definition_record(const CXXRecordDecl &record) {
    if (const auto *definition = record.getDefinition()) {
        return definition;
    }
    if (const auto *specialization = llvm::dyn_cast<ClassTemplateSpecializationDecl>(&record)) {
        if (const auto *specialized_template = specialization->getSpecializedTemplate()) {
            if (const auto *templated_decl = specialized_template->getTemplatedDecl()) {
                if (const auto *definition = templated_decl->getDefinition()) {
                    return definition;
                }
            }
        }
    }
    return nullptr;
}

} // namespace

MockUsageCollector::MockUsageCollector(std::vector<MockClassInfo> &out) : out_(out) {}

void MockUsageCollector::report(const SourceManager &sm, SourceLocation loc, std::string_view message) const {
    if (loc.isInvalid()) {
        log_err("gentest_codegen: {}\n", message);
        return;
    }
    const SourceLocation  spelling = sm.getSpellingLoc(loc);
    const llvm::StringRef file     = sm.getFilename(spelling);
    const unsigned        line     = sm.getSpellingLineNumber(spelling);
    if (!file.empty()) {
        log_err("gentest_codegen: {}:{}: {}\n", file.str(), line, message);
    } else {
        log_err("gentest_codegen: {}\n", message);
    }
}

void MockUsageCollector::handle_mock_target_type(const QualType &target_type, SourceLocation use_loc,
                                                 const MatchFinder::MatchResult &result) {
    if (target_type.isNull()) {
        had_error_ = true;
        report(*result.SourceManager, use_loc, "gentest::mock argument resolves to an invalid type");
        return;
    }
    if (target_type->isDependentType()) {
        return;
    }

    const auto *record = target_type->getAsCXXRecordDecl();
    if (record == nullptr) {
        had_error_ = true;
        report(*result.SourceManager, use_loc, "gentest::mock argument is not a class or struct type");
        return;
    }

    // `gentest::mock<Tmpl<Args>>` alone does not instantiate the target
    // specialization, nor does `gentest::mock<Tmpl<Args>::Member>`. Instantiate
    // it now, as the generated registry will, so members are read from the
    // specialization rather than from the primary template's pattern (whose
    // dependent signatures and exception specifications cannot be reproduced).
    if (sema_ != nullptr && record->getDefinition() == nullptr) {
        (void)sema_->isCompleteType(use_loc.isValid() ? use_loc : record->getLocation(), target_type);
    }

    const auto *definition_record = resolve_mock_target_definition_record(*record);
    if (definition_record == nullptr) {
        had_error_ = true;
        report(*result.SourceManager, use_loc,
               "gentest::mock<T>: target type is incomplete here; move the interface to a header and include it before the generated mock "
               "registry.");
        return;
    }

    const auto          *canonical = record->getCanonicalDecl();
    const ASTContext    &ctx       = *result.Context;
    const SourceManager &sm        = *result.SourceManager;
    const SourceLocation def_loc   = sm.getFileLoc(definition_record->getBeginLoc());
    const std::string    use_file  = resolve_definition_file(sm, use_loc);
    if (const auto it = seen_.find(canonical); it != seen_.end()) {
        auto &existing = out_[it->second];
        if (!use_file.empty() && std::ranges::find(existing.use_files, use_file) == existing.use_files.end()) {
            existing.use_files.push_back(use_file);
        }
        return;
    }

    if (record->isUnion()) {
        had_error_ = true;
        report(*result.SourceManager, use_loc, "gentest::mock does not support union types");
        return;
    }

    {
        bool               in_anonymous_ns = false;
        const DeclContext *ctx             = record->getDeclContext();
        while (ctx != nullptr) {
            if (const auto *ns = llvm::dyn_cast<NamespaceDecl>(ctx)) {
                if (ns->isAnonymousNamespace()) {
                    in_anonymous_ns = true;
                    break;
                }
            }
            ctx = ctx->getParent();
        }
        if (in_anonymous_ns) {
            had_error_ = true;
            report(*result.SourceManager, use_loc,
                   "gentest::mock<T>: cannot mock a type in an anonymous namespace; move it to a named namespace");
            return;
        }
        if (definition_record->isLocalClass()) {
            had_error_ = true;
            report(*result.SourceManager, use_loc,
                   "gentest::mock<T>: cannot mock a local class defined inside a function; move it to namespace scope");
            return;
        }
    }

    if (definition_record->hasAttr<FinalAttr>() || definition_record->isEffectivelyFinal()) {
        had_error_ = true;
        report(*result.SourceManager, use_loc, "gentest::mock cannot mock a final class");
        return;
    }

    const auto *dtor = definition_record->getDestructor();
    if (dtor && dtor->getAccess() == AS_private) {
        had_error_ = true;
        report(*result.SourceManager, use_loc, "gentest::mock requires a non-private destructor");
        return;
    }
    for (const auto *method : definition_record->methods()) {
        if (llvm::isa<CXXConstructorDecl>(method) || llvm::isa<CXXDestructorDecl>(method)) {
            continue;
        }
        if (method->isDeleted()) {
            continue;
        }
        if (method->isPureVirtual() && method->getAccess() == AS_private) {
            had_error_ = true;
            report(*result.SourceManager, use_loc,
                   fmt::format("gentest::mock cannot mock private pure virtual methods: {}", method->getQualifiedNameAsString()));
            return;
        }
    }
    if (definition_record->isPolymorphic()) {
        CXXFinalOverriderMap final_overriders;
        definition_record->getFinalOverriders(final_overriders);
        for (const auto &entry : final_overriders) {
            const auto &overriding_methods = entry.second;
            for (const auto &subobject_entry : overriding_methods) {
                for (const auto &overrider : subobject_entry.second) {
                    const auto *method = overrider.Method;
                    if (method == nullptr || !method->isPureVirtual() || method->getAccess() != AS_private) {
                        continue;
                    }
                    had_error_ = true;
                    report(*result.SourceManager, use_loc,
                           fmt::format("gentest::mock cannot mock private pure virtual methods: {}", method->getQualifiedNameAsString()));
                    return;
                }
            }
        }
    }

    MockClassInfo info;
    info.qualified_name             = trim_leading_global_qualifier(print_type(target_type, ctx));
    info.display_name               = info.qualified_name;
    info.derive_for_virtual         = definition_record->isPolymorphic();
    info.is_template_specialization = llvm::isa<ClassTemplateSpecializationDecl>(definition_record->getCanonicalDecl());
    if (const auto enclosing_scope = find_non_namespace_attachment_scope(*definition_record)) {
        info.enclosing_record_scope = *enclosing_scope;
    }
    if (const auto *record_dtor = definition_record->getDestructor()) {
        info.has_virtual_destructor = record_dtor->isVirtual();
    } else {
        info.has_virtual_destructor = false;
    }
    info.has_accessible_default_ctor = has_accessible_default_ctor(*definition_record, ctx, sema_);

    const std::string definition_file   = resolve_definition_file(sm, def_loc);
    const auto        definition_module = named_module_name_from_file(definition_file);
    const bool attached_to_named_module = is_in_named_module_compat(*definition_record) && !is_from_header_unit_compat(*definition_record);
    const bool from_named_module        = attached_to_named_module || definition_module.has_value();
    if (definition_file.empty() || (looks_like_source_or_module_interface(definition_file) && !from_named_module)) {
        had_error_                 = true;
        const std::string location = definition_file.empty() ? std::string{"<unknown-file>"} : definition_file;
        report(sm, use_loc,
               fmt::format("gentest::mock<{}>: target definition must be in a header or header module (found in {})",
                           record->getQualifiedNameAsString(), location));
        return;
    }
    // A named-module mock is generated inside the module interface source that defines its
    // target. A target the module pulls in through an #include in its purview has no such
    // source, and used to be left without a mock.
    if (attached_to_named_module && !definition_module.has_value()) {
        had_error_              = true;
        const std::string owner = owning_named_module_name_compat(*definition_record);
        report(sm, use_loc,
               fmt::format("gentest::mock<{}>: the target belongs to named module '{}' but is defined in '{}'; named-module mocks need "
                           "the target defined in the module interface unit itself (or its header included in the global module "
                           "fragment instead)",
                           record->getQualifiedNameAsString(), owner.empty() ? std::string{"<unknown>"} : owner, definition_file));
        return;
    }
    info.definition_file = definition_file;
    if (!use_file.empty()) {
        info.use_files.push_back(use_file);
    }
    info.definition_kind = from_named_module ? MockClassInfo::DefinitionKind::NamedModule : MockClassInfo::DefinitionKind::HeaderLike;
    if (from_named_module) {
        if (!info.enclosing_record_scope.empty()) {
            had_error_ = true;
            report(sm, use_loc,
                   fmt::format("gentest::mock<{}>: named-module mock targets must be declared at namespace scope; nested type "
                               "scope '{}' is not supported",
                               record->getQualifiedNameAsString(), info.enclosing_record_scope));
            return;
        }
    }
    if (definition_module.has_value()) {
        info.definition_module_name      = *definition_module;
        info.attachment_insertion_offset = find_attachment_insertion_offset(*definition_record, ctx, sm);
        info.attachment_namespace_chain  = collect_attachment_namespace_chain(*definition_record, ctx, sm);
    }

    // Capture constructors (excluding the default ctor which is tracked via
    // has_accessible_default_ctor). For polymorphic targets, this list is used
    // to generate forwarding constructors so mocks don't require default
    // constructibility. `required` is the number of arguments that a call to
    // the constructor of the mock passes at least.
    auto report_missing_default = [&](const FunctionDecl &function, const ParmVarDecl *param) {
        if (param != nullptr) {
            report(sm, param->getLocation(),
                   fmt::format("warning: the mock of {} has no default argument for '{}', because the generated code cannot repeat it",
                               function.getQualifiedNameAsString(), param->getNameAsString()));
        }
    };
    llvm::SmallPtrSet<const Decl *, 16> captured_ctors;
    auto                                capture_ctor = [&](const CXXConstructorDecl *ctor, unsigned required) {
        if (ctor == nullptr)
            return;
        if (!captured_ctors.insert(ctor->getCanonicalDecl()).second)
            return;
        if (ctor->getNumParams() == 0)
            return;
        if (ctor->isCopyConstructor() || ctor->isMoveConstructor())
            return;
        if (ctor->isDeleted())
            return;
        if (!is_supported_access(ctor->getAccess()) || !satisfies_constraints(*ctor, sema_))
            return;

        // The mock inherits a constructor that it cannot declare, such as one
        // that takes a private type or has a requires-clause.
        auto       template_info    = capture_callable_template_info(*ctor, ctx);
        const bool can_print        = can_print_mock_signature(*ctor, ctx, info.derive_for_virtual);
        const bool can_be_inherited = info.derive_for_virtual && ctor->getAccess() == AS_public;
        if (can_be_inherited && (!can_print || template_info.is_constrained)) {
            info.inherits_constructors = true;
            return;
        }
        if (!can_print)
            return;

        MockCtorInfo ctor_info;
        ctor_info.is_explicit = ctor->isExplicit();
        // Preserve declared noexcept-ness so the generated forwarding ctors keep
        // matching the target's signature (e.g. std::is_nothrow_constructible).
        // The helper avoids Clang's canThrow() evaluation (see resolve_noexcept()).
        const ExceptionSpecResult ctor_spec = resolve_noexcept(*ctor, sema_, use_loc);
        if (ctor_spec.failed) {
            had_error_ = true;
            report(sm, use_loc,
                   fmt::format("gentest::mock<{}>: cannot resolve the exception specification of {}", info.qualified_name,
                               ctor->getQualifiedNameAsString()));
            return;
        }
        ctor_info.is_noexcept     = ctor_spec.is_noexcept;
        ctor_info.template_prefix = std::move(template_info.prefix);
        ctor_info.template_params = std::move(template_info.params);
        auto parameters           = capture_callable_parameters(*ctor, ctx, sema_, info.derive_for_virtual);
        ctor_info.parameters      = std::move(parameters.infos);
        for (unsigned i = 0; i < required; ++i) {
            ctor_info.parameters[i].default_arg.clear();
        }
        report_missing_default(*ctor, parameters.without_default);

        // Constructors that differ only in their constraints become one.
        const auto is_same = [&](const MockCtorInfo &other) {
            return other.template_prefix == ctor_info.template_prefix &&
                   std::ranges::equal(other.parameters, ctor_info.parameters, {}, &MockParamInfo::type, &MockParamInfo::type);
        };
        if (std::ranges::none_of(info.constructors, is_same)) {
            info.constructors.push_back(std::move(ctor_info));
        }
    };

    std::vector<const CXXConstructorDecl *> target_ctors;
    for (const auto *ctor : definition_record->ctors()) {
        // Clang adds a constructor for each inherited one that the code calls.
        if (ctor != nullptr && !ctor->isInheritingConstructor()) {
            target_ctors.push_back(ctor);
        }
    }
    std::vector<const ConstructorUsingShadowDecl *> inherited_ctors;
    for (const auto *decl : definition_record->decls()) {
        if (const auto *shadow = llvm::dyn_cast<ConstructorUsingShadowDecl>(decl)) {
            inherited_ctors.push_back(shadow);
        } else if (const auto *ft = llvm::dyn_cast<FunctionTemplateDecl>(decl)) {
            if (const auto *ctor = llvm::dyn_cast<CXXConstructorDecl>(ft->getTemplatedDecl())) {
                target_ctors.push_back(ctor);
            }
        }
    }
    for (const auto *ctor : target_ctors) {
        capture_ctor(ctor, 0);
    }

    const auto inherited_ctor = [](const ConstructorUsingShadowDecl *shadow) {
        const auto *inherited = shadow->getTargetDecl();
        const auto *templ     = llvm::dyn_cast<FunctionTemplateDecl>(inherited);
        return llvm::dyn_cast<CXXConstructorDecl>(templ != nullptr ? templ->getTemplatedDecl() : inherited);
    };
    std::ranges::transform(inherited_ctors, std::back_inserter(target_ctors), inherited_ctor);

    // The number of arguments that tell a call to an inherited constructor from
    // a call to another constructor of the target. Empty when none do.
    const auto required_arguments = [&](const CXXConstructorDecl &ctor) -> std::optional<unsigned> {
        const bool is_template = ctor.getDescribedFunctionTemplate() != nullptr;
        const auto conflicts   = [&](unsigned count) {
            return (count == 0 && info.has_accessible_default_ctor) ||
                   std::ranges::any_of(target_ctors, [&](const CXXConstructorDecl *other) {
                       return other != nullptr && other != &ctor && (other->getDescribedFunctionTemplate() != nullptr) == is_template &&
                              accepts_same_arguments(*other, ctor, count, ctx);
                   });
        };
        unsigned required = ctor.getNumParams();
        if (conflicts(required)) {
            return std::nullopt;
        }
        while (required > ctor.getMinRequiredArguments() && !conflicts(required - 1)) {
            --required;
        }
        return required;
    };

    // The mock inherits public constructors as the target does, so that the
    // compiler checks one only when a test calls it. Its own constructors win
    // over inherited ones. A protected constructor needs a public one that calls
    // it, which must compile even if no test does.
    for (const auto *shadow : inherited_ctors) {
        const auto *ctor = inherited_ctor(shadow);
        if (ctor == nullptr || ctor->getNumParams() == 0 || ctor->isCopyConstructor() || ctor->isMoveConstructor() || ctor->isDeleted()) {
            continue;
        }
        const auto is_usable = [&] {
            return sema_ == nullptr || ctor->getDescribedFunctionTemplate() != nullptr ||
                   !sema_
                        ->findInheritingConstructor(use_loc, const_cast<CXXConstructorDecl *>(ctor),
                                                    const_cast<ConstructorUsingShadowDecl *>(shadow))
                        ->isDeleted();
        };
        if (ctor->getAccess() == AS_public) {
            info.inherits_constructors = info.inherits_constructors || info.has_accessible_default_ctor || is_usable();
        } else if (const auto required = required_arguments(*ctor); required && is_usable()) {
            capture_ctor(ctor, *required);
        }
    }

    if (had_error_) {
        return;
    }

    // For polymorphic targets, require that at least one constructor is
    // accessible from the generated mock (default or non-default). Otherwise
    // the mock type would be impossible to instantiate.
    if (info.derive_for_virtual && !info.has_accessible_default_ctor && info.constructors.empty() && !info.inherits_constructors) {
        had_error_ = true;
        report(*result.SourceManager, use_loc,
               fmt::format("gentest::mock<{}>: target has no accessible constructors", record->getQualifiedNameAsString()));
        return;
    }

    // A mock in a named module is added to the unit that defines the target.
    const Module *owning_module = from_named_module ? definition_record->getOwningModule() : nullptr;
    const Module *module_unit   = owning_module != nullptr ? owning_module->getTopLevelModule() : nullptr;

    // Adds the base methods that `method` overrides, directly or through others.
    auto capture_overridden = [&](const CXXMethodDecl &method, MockMethodInfo &method_info) {
        llvm::SmallPtrSet<const CXXMethodDecl *, 8> visited;
        std::vector<const CXXMethodDecl *>          pending(method.begin_overridden_methods(), method.end_overridden_methods());
        while (!pending.empty()) {
            const auto *overridden = pending.back();
            pending.pop_back();
            if (!visited.insert(overridden->getCanonicalDecl()).second) {
                continue;
            }
            pending.insert(pending.end(), overridden->begin_overridden_methods(), overridden->end_overridden_methods());

            const auto spec        = resolve_noexcept(*overridden, sema_, use_loc);
            auto       declaration = inherited_declaration(*overridden, ctx, spec.is_noexcept, module_unit);
            // A covariant override can replace a return type that the unit cannot see.
            const bool is_nameable = module_unit == nullptr ||
                                     can_print_mock_type(overridden->getReturnType(), ctx, MockTypeSpelling::Canonical, false, module_unit);
            if (!spec.failed && !declaration.declaring_class.empty() && is_nameable && is_supported_access(overridden->getAccess()) &&
                !is_unavailable(*overridden)) {
                method_info.declarations.push_back(std::move(declaration));
            }
        }
    };

    std::vector<std::string> unhidden_method_names;
    std::vector<std::string> inaccessible_method_names;

    // Leaves out a method that the generated code cannot declare.
    auto omit_method = [&](const CXXMethodDecl &method, std::string_view reason) {
        const std::string name = method.getQualifiedNameAsString();
        if (method.isPureVirtual()) {
            had_error_ = true;
            report(sm, use_loc,
                   fmt::format("gentest::mock<{}>: cannot mock the pure virtual method {}, because {}", info.qualified_name, name, reason));
            return;
        }
        unhidden_method_names.push_back(method.getNameAsString());
        report(sm, method.getLocation(), fmt::format("warning: gentest::mock<{}> omits {}, because {}", info.qualified_name, name, reason));
    };

    llvm::SmallPtrSet<const CXXMethodDecl *, 32> captured_method_decls;
    std::vector<std::string>                     captured_method_signatures;
    std::vector<const CXXMethodDecl *>           captured_methods; // parallel to info.methods until those are sorted
    auto                                         capture_method = [&](const CXXMethodDecl *method) {
        if (llvm::isa<CXXConstructorDecl>(method) || llvm::isa<CXXDestructorDecl>(method)) {
            return;
        }
        // The mock itself is allocated through these.
        const auto operator_kind = method->getOverloadedOperator();
        if (operator_kind == OO_New || operator_kind == OO_Array_New || operator_kind == OO_Delete || operator_kind == OO_Array_Delete) {
            return;
        }
        if (!captured_method_decls.insert(method->getCanonicalDecl()).second || !satisfies_constraints(*method, sema_)) {
            return;
        }

        // The mock overrides a virtual method that the target inherits privately,
        // and names it through the base class. A using-declaration for the
        // target's name does not compile.
        auto access = access_through_target(*definition_record, *method, sema_);
        if (access == AS_private && method->getAccess() != AS_private && can_name_in_mock(*method->getParent(), ctx, false, module_unit)) {
            access = AS_protected;
            inaccessible_method_names.push_back(method->getNameAsString());
        }
        if (!is_supported_access(access)) {
            if (method->isPureVirtual()) {
                had_error_ = true;
                report(*result.SourceManager, use_loc,
                       fmt::format("gentest::mock cannot mock private pure virtual methods: {}", method->getQualifiedNameAsString()));
            }
            inaccessible_method_names.push_back(method->getNameAsString());
            return;
        }

        // Final overriders omit nonvirtual siblings. A using-declaration for
        // an inherited operator would still import the entire overload set.
        if (method->isOverloadedOperator() && method->getParent() != definition_record) {
            const auto overloads = method->getParent()->lookup(method->getDeclName());
            if (std::ranges::any_of(overloads, [](const NamedDecl *decl) { return !is_supported_access(decl->getAccess()); })) {
                inaccessible_method_names.push_back(method->getNameAsString());
            }
        }

        if (method->isDeleted()) {
            unhidden_method_names.push_back(method->getNameAsString());
            return;
        }
        if (method->isVirtual() && method->hasAttr<FinalAttr>()) {
            if (method->isPureVirtual()) {
                had_error_ = true;
                const std::string message =
                    fmt::format("gentest::mock cannot mock final pure virtual methods: {}", method->getQualifiedNameAsString());
                report(*result.SourceManager, use_loc, message);
            }
            unhidden_method_names.push_back(method->getNameAsString());
            const auto spec        = resolve_noexcept(*method, sema_, use_loc);
            const bool is_nameable = access == AS_public && !is_unavailable(*method) && can_print_mock_signature(*method, ctx, false);
            if (method->getParent() == definition_record && is_nameable && !spec.failed) {
                MockMethodInfo final_method;
                final_method.qualified_name = method->getQualifiedNameAsString();
                final_method.method_name    = method->getNameAsString();
                final_method.return_type    = print_return_type(method->getReturnType(), ctx, false);
                final_method.is_virtual     = true;
                final_method.is_final       = true;
                final_method.qualifiers     = capture_method_qualifiers(*method, spec.is_noexcept);
                for (unsigned i = 0; i < method->getNumParams(); ++i) {
                    MockParamInfo param;
                    param.type = print_type(without_top_level_qualifiers(method->getParamDecl(i)->getType(), ctx), ctx);
                    final_method.parameters.push_back(std::move(param));
                }
                final_method.declarations.push_back(MockMethodDeclarationInfo{
                    .declaring_class = "::" + info.qualified_name,
                    .return_type     = final_method.return_type,
                    .is_noexcept     = spec.is_noexcept,
                });
                info.final_methods.push_back(std::move(final_method));
            }
            return;
        }
        if (const std::string reason = unsupported_native_mock_method_reason(*method); !reason.empty()) {
            had_error_ = true;
            report(*result.SourceManager, use_loc, reason);
            return;
        }
        if (method->isCopyAssignmentOperator() || method->isMoveAssignmentOperator()) {
            return;
        }

        // Clang deduces the return type of a class template member on demand.
        const bool is_template = method->getDescribedFunctionTemplate() != nullptr;
        if (!is_template && method->getReturnType()->isUndeducedType() && sema_ != nullptr) {
            (void)sema_->DeduceReturnType(const_cast<CXXMethodDecl *>(method), use_loc, /*Diagnose=*/false);
        }
        if (has_undeduced_return_type(*method)) {
            omit_method(*method, "its return type is deduced from its body");
            return;
        }
        if (!can_print_mock_signature(*method, ctx, info.derive_for_virtual)) {
            omit_method(*method, "the generated code cannot name every type in its signature");
            return;
        }
        const bool has_dependent_return = is_template && ParameterDependentTypeFinder{}.found_in(method->getReturnType());
        if (has_dependent_return && access != AS_public) {
            omit_method(*method, "its return type depends on its parameters and the method is protected");
            return;
        }

        const ExceptionSpecResult method_spec = resolve_noexcept(*method, sema_, use_loc);
        if (method_spec.failed) {
            had_error_ = true;
            report(sm, use_loc,
                   fmt::format("gentest::mock<{}>: cannot resolve the exception specification of {}", info.qualified_name,
                               method->getQualifiedNameAsString()));
            return;
        }
        MockMethodInfo method_info;
        method_info.qualified_name         = method->getQualifiedNameAsString();
        method_info.method_name            = method->getNameAsString();
        method_info.return_type            = print_return_type(method->getReturnType(), ctx, is_template);
        method_info.is_protected           = access == AS_protected;
        method_info.is_static              = method->isStatic();
        method_info.is_virtual             = method->isVirtual();
        method_info.is_pure_virtual        = method->isPureVirtual();
        method_info.is_final               = method->hasAttr<FinalAttr>();
        method_info.is_variadic            = method->isVariadic();
        method_info.is_overloaded_operator = method->isOverloadedOperator();
        method_info.is_conversion_operator = llvm::isa<CXXConversionDecl>(method);
        method_info.qualifiers             = capture_method_qualifiers(*method, method_spec.is_noexcept);
        auto template_info                 = capture_callable_template_info(*method, ctx);
        method_info.template_prefix        = std::move(template_info.prefix);
        method_info.template_params        = std::move(template_info.params);
        method_info.is_constrained         = template_info.is_constrained;
        auto parameters                    = capture_callable_parameters(*method, ctx, sema_, info.derive_for_virtual);
        method_info.parameters             = std::move(parameters.infos);
        report_missing_default(*method, parameters.without_default);
        if (has_dependent_return) {
            method_info.return_type = print_call_type(method_info, "::" + info.qualified_name);

            // GCC does not see that the mocked template hides the original,
            // because the return types are spelled differently. After a
            // using-declaration for a sibling, their calls are ambiguous.
            inaccessible_method_names.push_back(method_info.method_name);
        }

        // Record every declaration that a call to the mocked method can go through.
        if (method->getParent() == definition_record) {
            method_info.declarations.push_back(MockMethodDeclarationInfo{
                .declaring_class = "::" + info.qualified_name,
                .return_type     = method_info.return_type,
                .is_protected    = method_info.is_protected,
                .is_noexcept     = method_spec.is_noexcept,
            });
        } else {
            auto declaration = inherited_declaration(*method, ctx, method_spec.is_noexcept, module_unit);
            if (declaration.declaring_class.empty()) {
                declaration.is_protected = method_info.is_protected;
            }
            method_info.declarations.push_back(std::move(declaration));
        }
        capture_overridden(*method, method_info);

        const std::string signature = method_signature_key(method_info);
        const auto        existing  = std::ranges::find(captured_method_signatures, signature);
        if (existing == captured_method_signatures.end()) {
            captured_method_signatures.push_back(signature);
            captured_methods.push_back(method);
            info.methods.push_back(std::move(method_info));
            return;
        }
        const auto index = static_cast<std::size_t>(existing - captured_method_signatures.begin());
        if (is_template) {
            // Overloads that differ only in their constraints share one member.
            // The target selects between them.
            info.methods[index].is_constrained = info.methods[index].is_constrained || method_info.is_constrained;
            return;
        }

        // Two bases declare the method and the target overrides neither. One
        // member of the mock overrides both, so it needs the strictest
        // exception specification and the most derived return type.
        auto       &merged        = info.methods[index];
        const auto *merged_method = captured_methods[index];
        if (returns_derived_class(method->getReturnType(), merged_method->getReturnType())) {
            merged.return_type      = method_info.return_type;
            captured_methods[index] = method;
        } else if (method_info.return_type != merged.return_type &&
                   !returns_derived_class(merged_method->getReturnType(), method->getReturnType())) {
            had_error_ = true;
            report(sm, use_loc,
                   fmt::format("gentest::mock<{}>: no method can override both {} and {}, because their return types are unrelated",
                               info.qualified_name, merged_method->getQualifiedNameAsString(), method->getQualifiedNameAsString()));
            return;
        }
        merged.qualifiers.is_noexcept = merged.qualifiers.is_noexcept || method_spec.is_noexcept;
        merged.is_protected           = merged.is_protected && method_info.is_protected;
        std::ranges::move(method_info.declarations, std::back_inserter(merged.declarations));
    };

    for (const auto *method : definition_record->methods()) {
        capture_method(method);
    }
    if (had_error_) {
        return;
    }

    // Also capture function template declarations (non-virtual in practice).
    for (const auto *decl : definition_record->decls()) {
        if (const auto *ft = llvm::dyn_cast<FunctionTemplateDecl>(decl)) {
            if (const auto *templated = llvm::dyn_cast<CXXMethodDecl>(ft->getTemplatedDecl())) {
                capture_method(templated);
            }
        }
    }
    if (had_error_) {
        return;
    }
    if (definition_record->isPolymorphic()) {
        CXXFinalOverriderMap final_overriders;
        definition_record->getFinalOverriders(final_overriders);
        for (const auto &entry : final_overriders) {
            const auto &overriding_methods = entry.second;
            for (const auto &subobject_entry : overriding_methods) {
                for (const auto &overrider : subobject_entry.second) {
                    const auto *method = overrider.Method;
                    if (method == nullptr || !method->isVirtual()) {
                        continue;
                    }
                    capture_method(method);
                }
            }
        }
    }
    if (had_error_) {
        return;
    }

    if (sema_ != nullptr) {
        for (std::size_t i = 0; i < info.methods.size(); ++i) {
            LookupResult lookup(*sema_, captured_methods[i]->getDeclName(), use_loc, Sema::LookupMemberName);
            lookup.suppressDiagnostics();
            sema_->LookupQualifiedName(lookup, const_cast<CXXRecordDecl *>(definition_record));

            // `&Target::name` cannot be formed when the lookup finds two bases.
            info.methods[i].has_ambiguous_name = lookup.isAmbiguous();

            // An overload that a using-declaration takes from a base class
            // stays callable next to the mocked ones.
            for (auto found = lookup.begin(); !lookup.isAmbiguous() && found != lookup.end(); ++found) {
                const auto *method = llvm::dyn_cast_or_null<CXXMethodDecl>((*found)->getUnderlyingDecl()->getAsFunction());
                if (method != nullptr && !captured_method_decls.contains(method->getCanonicalDecl())) {
                    auto &names = found.getAccess() == AS_public || found.getAccess() == AS_protected ? unhidden_method_names
                                                                                                      : inaccessible_method_names;
                    names.push_back(method->getNameAsString());
                }
            }
        }
    }

    std::vector<std::string> captured_method_names;
    captured_method_names.reserve(info.methods.size());
    for (const auto &method : info.methods) {
        captured_method_names.push_back(method.method_name);

        // The constraints of the mocked template are not equivalent to those of
        // the original, so a using-declaration would make its calls ambiguous.
        if (method.is_constrained) {
            inaccessible_method_names.push_back(method.method_name);
        }

        // EXPECT_CALL can expose an operator by name only when none of its
        // overloads are private. Apply the same access check as for base methods.
        if (method.is_protected && method.is_overloaded_operator) {
            unhidden_method_names.push_back(method.method_name);
        }
    }
    std::ranges::sort(captured_method_names);
    const auto captured_tail = std::ranges::unique(captured_method_names);
    captured_method_names.erase(captured_tail.begin(), captured_tail.end());

    std::ranges::sort(inaccessible_method_names);
    const auto inaccessible_tail = std::ranges::unique(inaccessible_method_names);
    inaccessible_method_names.erase(inaccessible_tail.begin(), inaccessible_tail.end());

    std::ranges::sort(unhidden_method_names);
    const auto unhidden_tail = std::ranges::unique(unhidden_method_names);
    unhidden_method_names.erase(unhidden_tail.begin(), unhidden_tail.end());
    for (const auto &name : unhidden_method_names) {
        if (std::ranges::binary_search(captured_method_names, name) && !std::ranges::binary_search(inaccessible_method_names, name)) {
            info.unhidden_method_names.push_back(name);
        }
    }

    // Stable order for deterministic output.
    std::ranges::sort(info.methods, {}, method_sort_key);

    out_.push_back(std::move(info));
    seen_[canonical] = out_.size() - 1;
}

void MockUsageCollector::handle_specialization(const ClassTemplateSpecializationDecl &decl, const MatchFinder::MatchResult &result) {
    if (decl.getTemplateArgs().size() == 0) {
        had_error_ = true;
        report(*result.SourceManager, decl.getBeginLoc(), "gentest::mock requires at least one template argument");
        return;
    }

    const TemplateArgument &first = decl.getTemplateArgs().get(0);
    if (first.getKind() != TemplateArgument::Type) {
        had_error_ = true;
        report(*result.SourceManager, decl.getBeginLoc(), "gentest::mock expects a type argument");
        return;
    }

    const SourceLocation use_loc = decl.getPointOfInstantiation().isValid() ? decl.getPointOfInstantiation() : decl.getBeginLoc();
    handle_mock_target_type(first.getAsType(), use_loc, result);
}

void MockUsageCollector::handle_typedef(const TypedefNameDecl &decl, const MatchFinder::MatchResult &result) {
    const QualType underlying = decl.getUnderlyingType();
    if (const auto *specialization = underlying->getAs<TemplateSpecializationType>()) {
        const TemplateDecl *template_decl = specialization->getTemplateName().getAsTemplateDecl();
        if (template_decl != nullptr && template_decl->getQualifiedNameAsString() == "gentest::mock") {
            const auto args = specialization->template_arguments();
            if (args.empty()) {
                had_error_ = true;
                report(*result.SourceManager, decl.getBeginLoc(), "gentest::mock requires at least one template argument");
                return;
            }

            const TemplateArgument &first = args.front();
            if (first.getKind() != TemplateArgument::Type) {
                had_error_ = true;
                report(*result.SourceManager, decl.getBeginLoc(), "gentest::mock expects a type argument");
                return;
            }

            handle_mock_target_type(first.getAsType(), decl.getLocation(), result);
            return;
        }
    }

    if (const auto *type_source = decl.getTypeSourceInfo()) {
        for (TypeLoc type_loc = type_source->getTypeLoc(); !type_loc.isNull(); type_loc = type_loc.getNextTypeLoc()) {
            if (const auto specialization_loc = type_loc.getAs<TemplateSpecializationTypeLoc>()) {
                const TemplateDecl *template_decl = specialization_loc.getTypePtr()->getTemplateName().getAsTemplateDecl();
                if (template_decl == nullptr || template_decl->getQualifiedNameAsString() != "gentest::mock") {
                    continue;
                }

                if (specialization_loc.getNumArgs() == 0) {
                    had_error_ = true;
                    report(*result.SourceManager, decl.getBeginLoc(), "gentest::mock requires at least one template argument");
                    return;
                }

                const TemplateArgumentLoc &first_loc = specialization_loc.getArgLoc(0);
                const TemplateArgument    &first     = first_loc.getArgument();
                if (first.getKind() != TemplateArgument::Type) {
                    had_error_ = true;
                    report(*result.SourceManager, decl.getBeginLoc(), "gentest::mock expects a type argument");
                    return;
                }

                handle_mock_target_type(first.getAsType(), decl.getLocation(), result);
                return;
            }
        }
    }

    const auto *record                = underlying->getAsCXXRecordDecl();
    const auto *record_specialization = llvm::dyn_cast_or_null<ClassTemplateSpecializationDecl>(record);
    if (record_specialization == nullptr || record_specialization->getSpecializedTemplate() == nullptr ||
        record_specialization->getSpecializedTemplate()->getQualifiedNameAsString() != "gentest::mock") {
        return;
    }

    if (record_specialization->getTemplateArgs().size() == 0) {
        had_error_ = true;
        report(*result.SourceManager, decl.getBeginLoc(), "gentest::mock requires at least one template argument");
        return;
    }

    const TemplateArgument &first = record_specialization->getTemplateArgs().get(0);
    if (first.getKind() != TemplateArgument::Type) {
        had_error_ = true;
        report(*result.SourceManager, decl.getBeginLoc(), "gentest::mock expects a type argument");
        return;
    }

    handle_mock_target_type(first.getAsType(), decl.getLocation(), result);
}

void MockUsageCollector::run(const MatchFinder::MatchResult &result) {
    if (const auto *spec = result.Nodes.getNodeAs<ClassTemplateSpecializationDecl>("gentest.mock")) {
        handle_specialization(*spec, result);
    }
    if (const auto *alias = result.Nodes.getNodeAs<TypedefNameDecl>("gentest.mock.alias")) {
        handle_typedef(*alias, result);
    }
}

bool MockUsageCollector::has_errors() const { return had_error_; }

void register_mock_matchers(MatchFinder &finder, MockUsageCollector &collector) {
    finder.addMatcher(classTemplateSpecializationDecl(hasName("gentest::mock"), unless(isImplicit()), unless(isExpansionInSystemHeader()))
                          .bind("gentest.mock"),
                      &collector);
    finder.addMatcher(typedefNameDecl(unless(isImplicit()), unless(isExpansionInSystemHeader())).bind("gentest.mock.alias"), &collector);
}

} // namespace gentest::codegen
