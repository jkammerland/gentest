#include "mock_type_printer.hpp"

#include <algorithm>
#include <clang/AST/APValue.h>
#include <clang/AST/ASTConcept.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/PrettyPrinter.h>
#include <clang/AST/TemplateBase.h>
#include <clang/AST/TemplateName.h>
#include <clang/Basic/Module.h>
#include <cstdint>
#include <fmt/format.h>
#include <llvm/ADT/APFloat.h>
#include <llvm/ADT/APSInt.h>
#include <llvm/ADT/ArrayRef.h>
#include <llvm/ADT/STLExtras.h>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/Casting.h>
#include <llvm/Support/raw_ostream.h>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gentest::codegen {
namespace {

using clang::QualType;

[[nodiscard]] clang::PrintingPolicy fallback_policy(const clang::ASTContext &ctx) {
    auto policy = clang::PrintingPolicy(ctx.getLangOpts());
    policy.adjustForCPlusPlus();
    policy.SuppressScope          = false;
    policy.FullyQualifiedName     = true;
    policy.SuppressUnwrittenScope = false;
    return policy;
}

// The modules that `unit` imports, directly or because an import exports them.
[[nodiscard]] llvm::SmallPtrSet<const clang::Module *, 16> imported_modules(const clang::Module &unit) {
    llvm::SmallVector<clang::Module *, 16> pending;
    unit.getExportedModules(pending);
    for (clang::Module *imported : unit.Imports) {
        pending.push_back(imported);
    }

    llvm::SmallPtrSet<const clang::Module *, 16> modules;
    while (!pending.empty()) {
        const clang::Module *imported = pending.pop_back_val()->getTopLevelModule();
        if (modules.insert(imported).second) {
            imported->getExportedModules(pending);
        }
    }
    return modules;
}

// True when code in `unit` can name the namespace-scope entity `decl`. From an
// imported module it can name only what that module exports, which leaves out
// the headers in its global module fragment.
[[nodiscard]] bool is_visible_in_module_unit(const clang::Decl &decl, const clang::Module &unit) {
    const auto imports = imported_modules(unit);
    return llvm::any_of(decl.redecls(), [&](const clang::Decl *declaration) {
        const clang::Module *owner = declaration->getOwningModule();
        if (owner == nullptr) {
            return false;
        }
        owner = owner->getTopLevelModule();
        return owner == &unit || (imports.contains(owner) && (owner->isHeaderLikeModule() || declaration->isInExportDeclContext()));
    });
}

// Builds C++ type spellings declarator-first: `inner` is the part of the
// declarator that has already been printed (for example `*` or `(&)[2]`),
// and every type node wraps it before handing it to its own element type.
class GlobalTypePrinter {
  public:
    GlobalTypePrinter(const clang::ASTContext &ctx, MockTypeSpelling spelling, const clang::Module *module_unit = nullptr)
        : ctx_(ctx), spelling_(spelling), policy_(fallback_policy(ctx)), module_unit_(module_unit) {}

    [[nodiscard]] std::string print_with_declarator(QualType type, std::string declarator) const {
        if (spelling_ == MockTypeSpelling::Canonical) {
            type = ctx_.getCanonicalType(type);
        }
        return print(type, std::move(declarator));
    }

    [[nodiscard]] std::optional<std::string> print_declaration_name(const clang::NamedDecl &decl) const {
        auto scope = print_scope(decl);
        if (!scope || decl.getDeclName().isEmpty()) {
            return std::nullopt;
        }
        return "::" + *scope + decl.getDeclName().getAsString();
    }

    [[nodiscard]] std::string print_argument(const clang::TemplateArgument &arg) const {
        std::vector<std::string> printed;
        append_template_argument(printed, arg, /*include_type=*/true);
        return printed.empty() ? std::string{} : printed.front();
    }

    [[nodiscard]] std::string print_constraint(const clang::NamedDecl &named_concept, llvm::ArrayRef<clang::TemplateArgument> args) const {
        const auto        name = print_named_decl(named_concept);
        const std::string text = name ? *name : named_concept.getNameAsString();
        return args.empty() ? text : text + print_written_template_arguments(args);
    }

    // Mirrors print(): checks the names that it writes for `type`.
    [[nodiscard]] bool can_print(QualType type, bool derives_from_target) const {
        const auto check = [&](QualType next) { return can_print(next, derives_from_target); };
        if (spelling_ == MockTypeSpelling::Canonical) {
            type = ctx_.getCanonicalType(type);
        }
        const clang::Type *node = peel_transparent_sugar(type).getTypePtr();
        if (print_va_list(*node, {}, {})) {
            return true;
        }
        if (const QualType pointee = node->getPointeeType(); !pointee.isNull()) {
            const auto *member_pointer = llvm::dyn_cast<clang::MemberPointerType>(node);
            const auto *record         = member_pointer != nullptr ? member_pointer->getMostRecentCXXRecordDecl() : nullptr;
            return check(pointee) && (record == nullptr || can_name(*record, derives_from_target));
        }
        if (const auto *array = llvm::dyn_cast<clang::ArrayType>(node)) {
            return check(array->getElementType());
        }
        if (const auto *function = llvm::dyn_cast<clang::FunctionProtoType>(node)) {
            return check(function->getReturnType()) && std::ranges::all_of(function->param_types(), check);
        }
        if (const auto *expansion = llvm::dyn_cast<clang::PackExpansionType>(node)) {
            return check(expansion->getPattern());
        }
        if (const auto *tag = llvm::dyn_cast<clang::TagType>(node)) {
            return print_tag_decl(*tag->getDecl()).has_value() && can_name(*tag->getDecl(), derives_from_target);
        }
        if (const auto *specialization = llvm::dyn_cast<clang::TemplateSpecializationType>(node)) {
            const auto *decl = specialization->getTemplateName().getAsTemplateDecl();
            return (decl == nullptr || can_name(*decl, derives_from_target)) &&
                   can_print(specialization->template_arguments(), derives_from_target);
        }
        return true;
    }

    // The mock reads the protected names of its base class, but never private ones.
    [[nodiscard]] bool can_name(const clang::NamedDecl &decl, bool derives_from_target) const {
        for (const clang::Decl *current = &decl; current != nullptr;) {
            if (const auto *specialization = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(current)) {
                if (!can_print(specialization->getTemplateArgs().asArray(), derives_from_target)) {
                    return false;
                }
                current = specialization->getSpecializedTemplate();
            }
            const clang::AccessSpecifier access = current->getAccess();
            if (access == clang::AS_private || (access == clang::AS_protected && !derives_from_target)) {
                return false;
            }
            const clang::DeclContext *context = current->getDeclContext();
            if (module_unit_ != nullptr && llvm::isa<clang::NamedDecl>(current) && !llvm::isa<clang::NamespaceDecl>(current) &&
                context->getRedeclContext()->isFileContext() && !is_visible_in_module_unit(*current, *module_unit_)) {
                return false;
            }
            current = context != nullptr ? clang::Decl::castFromDeclContext(context) : nullptr;
        }
        return true;
    }

  private:
    [[nodiscard]] bool can_print(llvm::ArrayRef<clang::TemplateArgument> args, bool derives_from_target) const {
        return std::ranges::all_of(args, [&](const clang::TemplateArgument &arg) { return can_print(arg, derives_from_target); });
    }

    [[nodiscard]] bool can_print(const clang::TemplateArgument &arg, bool derives_from_target) const {
        switch (arg.getKind()) {
        case clang::TemplateArgument::Pack: return can_print(arg.pack_elements(), derives_from_target);
        case clang::TemplateArgument::Type: return can_print(arg.getAsType(), derives_from_target);
        case clang::TemplateArgument::Integral: return can_print(arg.getIntegralType(), derives_from_target);
        case clang::TemplateArgument::Declaration:
            return print_declaration_argument(arg).has_value() &&
                   (llvm::isa<clang::TemplateParamObjectDecl>(arg.getAsDecl()) || can_name(*arg.getAsDecl(), derives_from_target));
        case clang::TemplateArgument::StructuralValue:
            return print_value(arg.getAsStructuralValue(), arg.getStructuralValueType()).has_value();
        case clang::TemplateArgument::Template: {
            const auto *decl = arg.getAsTemplate().getAsTemplateDecl();
            return decl == nullptr || can_name(*decl, derives_from_target);
        }
        default: return true;
        }
    }

    [[nodiscard]] std::string print(QualType type, std::string inner) const {
        if (type.isNull()) {
            return inner;
        }
        type = peel_transparent_sugar(type);

        const clang::SplitQualType split = type.split();
        const clang::Type         *node  = split.Ty;
        const clang::Qualifiers    quals = split.Quals;

        if (auto text = print_va_list(*node, quals, inner)) {
            return std::move(*text);
        }
        if (const auto *pointer = llvm::dyn_cast<clang::PointerType>(node)) {
            return print_pointer_like(pointer->getPointeeType(), "*", quals, inner);
        }
        if (const auto *reference = llvm::dyn_cast<clang::ReferenceType>(node)) {
            const char *sigil = llvm::isa<clang::LValueReferenceType>(reference) ? "&" : "&&";
            return print_pointer_like(reference->getPointeeType(), sigil, quals, inner);
        }
        if (const auto *member_pointer = llvm::dyn_cast<clang::MemberPointerType>(node)) {
            const auto *record = member_pointer->getMostRecentCXXRecordDecl();
            const auto  owner  = record != nullptr ? print_tag_decl(*record) : std::nullopt;
            if (!owner) {
                return print_fallback(type, inner);
            }
            // Parenthesize even data member pointers: MSVC otherwise parses the
            // leading global scope after the pointee as part of its type name.
            return print_pointer_like(member_pointer->getPointeeType(), *owner + "::*", quals, inner, true);
        }
        if (const auto *array = llvm::dyn_cast<clang::ArrayType>(node)) {
            return print_array(*array, quals, type, std::move(inner));
        }
        if (const auto *function = llvm::dyn_cast<clang::FunctionProtoType>(node)) {
            return print_function(*function, std::move(inner));
        }
        if (const auto *tag = llvm::dyn_cast<clang::TagType>(node)) {
            if (const auto name = print_tag_decl(*tag->getDecl())) {
                return leaf(*name, quals, inner);
            }
            return print_fallback(type, inner);
        }
        if (const auto *typedef_type = llvm::dyn_cast<clang::TypedefType>(node)) {
            // peel_transparent_sugar() only keeps typedefs whose scope is printable.
            if (const auto name = print_named_decl(*typedef_type->getDecl())) {
                return leaf(*name, quals, inner);
            }
            return print_fallback(type, inner);
        }
        if (const auto *specialization = llvm::dyn_cast<clang::TemplateSpecializationType>(node)) {
            if (const auto name = print_template_name(specialization->getTemplateName())) {
                return leaf(*name + print_written_template_arguments(specialization->template_arguments()), quals, inner);
            }
            return print_fallback(type, inner);
        }
        if (const auto *parameter = llvm::dyn_cast<clang::TemplateTypeParmType>(node)) {
            // Clang names the parameter of `void f(auto)` `auto:1`.
            const auto *decl       = parameter->getDecl();
            const auto *identifier = parameter->getIdentifier();
            if (identifier == nullptr || (decl != nullptr && decl->isImplicit())) {
                return leaf(mock_template_parameter_name(parameter->getIndex()), quals, inner);
            }
            return leaf(identifier->getName().str(), quals, inner);
        }
        if (const auto *placeholder = llvm::dyn_cast<clang::AutoType>(node); placeholder != nullptr && placeholder->isConstrained()) {
            const std::string constraint =
                print_constraint(*placeholder->getTypeConstraintConcept(), placeholder->getTypeConstraintArguments());
            return leaf(constraint + (placeholder->isDecltypeAuto() ? " decltype(auto)" : " auto"), quals, inner);
        }
        if (const auto *deduced = llvm::dyn_cast<clang::DeducedTemplateSpecializationType>(node)) {
            if (const auto name = print_template_name(deduced->getTemplateName())) {
                return leaf(*name, quals, inner);
            }
        }
        if (const auto *expansion = llvm::dyn_cast<clang::PackExpansionType>(node)) {
            std::string text = print(expansion->getPattern(), {}) + "...";
            if (!inner.empty()) {
                text += ' ';
                text += inner;
            }
            return text;
        }
        return print_fallback(type, inner);
    }

    [[nodiscard]] bool is_va_list_tag(QualType type) const {
        const auto *tag         = type->getAsTagDecl();
        const auto *va_list_tag = tag != nullptr ? ctx_.getVaListTagDecl() : nullptr;
        return va_list_tag != nullptr && va_list_tag->getCanonicalDecl() == tag->getCanonicalDecl();
    }

    // Some ABIs define va_list as a class, or as an array of one, whose name is
    // reserved for the compiler. Spell such types through std::va_list. GCC
    // warns about dropped attributes when a pointer is formed from the element
    // type, so take a decayed parameter from the array itself.
    [[nodiscard]] std::optional<std::string> print_va_list(const clang::Type &node, clang::Qualifiers quals,
                                                           const std::string &inner) const {
        const bool is_array = ctx_.getBuiltinVaListType()->isArrayType();
        if (const auto *pointer = llvm::dyn_cast<clang::PointerType>(&node); pointer != nullptr && is_array) {
            const QualType pointee = pointer->getPointeeType();
            if (is_va_list_tag(pointee)) {
                return leaf("::std::decay_t<" + leaf("::std::va_list", pointee.getCanonicalType().getQualifiers(), {}) + ">", quals, inner);
            }
        }
        if (const auto *array = llvm::dyn_cast<clang::ConstantArrayType>(&node); array != nullptr && is_array) {
            if (array->getSize() == 1 && is_va_list_tag(array->getElementType())) {
                return leaf("::std::va_list", quals + array->getElementType().getCanonicalType().getQualifiers(), inner);
            }
        }
        if (llvm::isa<clang::TagType>(node) && is_va_list_tag(QualType(&node, 0))) {
            return leaf(is_array ? "::std::remove_extent_t<::std::va_list>" : "::std::va_list", quals, inner);
        }
        return std::nullopt;
    }

    // Typedefs and template specializations are kept as written when their
    // names can be spelled from the global namespace. An alias that the mock
    // may not access is replaced by its type. Every other sugar node
    // (elaborated keywords, parentheses, attributes, substituted template
    // parameters, using-declarations, deduced and decltype types) is looked
    // through.
    [[nodiscard]] bool keeps_sugar(const clang::Type &node) const {
        if (const auto *typedef_type = llvm::dyn_cast<clang::TypedefType>(&node)) {
            const auto *decl = typedef_type->getDecl();
            return !decl->getDeclContext()->isDependentContext() && print_named_decl(*decl).has_value() && can_name(*decl, false);
        }
        if (const auto *specialization = llvm::dyn_cast<clang::TemplateSpecializationType>(&node)) {
            const auto *decl = specialization->getTemplateName().getAsTemplateDecl();
            return !specialization->isTypeAlias() || decl == nullptr || can_name(*decl, false);
        }
        return false;
    }

    [[nodiscard]] QualType peel_transparent_sugar(QualType type) const {
        while (!type.isNull() && !keeps_sugar(*type.getTypePtr())) {
            const QualType next = type.getSingleStepDesugaredType(ctx_);
            if (next == type) {
                break;
            }
            type = next;
        }
        return type;
    }

    [[nodiscard]] bool needs_declarator_parens(QualType pointee) const {
        const auto *node = peel_transparent_sugar(pointee).getTypePtrOrNull();
        return node != nullptr && (llvm::isa<clang::FunctionType>(node) || llvm::isa<clang::ArrayType>(node));
    }

    [[nodiscard]] std::string qualifier_text(clang::Qualifiers quals) const { return quals.getAsString(policy_); }

    [[nodiscard]] std::string leaf(const std::string &name, clang::Qualifiers quals, const std::string &inner) const {
        std::string text;
        if (!quals.empty()) {
            text = qualifier_text(quals);
            text += ' ';
        }
        text += name;
        if (!inner.empty()) {
            // Match Clang's spelling: `int[2]`, but `int *` and `void (int)`.
            if (inner.front() != '[') {
                text += ' ';
            }
            text += inner;
        }
        return text;
    }

    [[nodiscard]] std::string print_pointer_like(QualType pointee, std::string sigil, clang::Qualifiers quals, const std::string &inner,
                                                 bool parenthesize = false) const {
        std::string declarator = std::move(sigil);
        if (!quals.empty()) {
            declarator += qualifier_text(quals);
            if (!inner.empty()) {
                declarator += ' ';
            }
        }
        declarator += inner;
        if (parenthesize || needs_declarator_parens(pointee)) {
            declarator = "(" + declarator + ")";
        }
        return print(pointee, std::move(declarator));
    }

    [[nodiscard]] std::string print_array(const clang::ArrayType &array, clang::Qualifiers quals, QualType type, std::string inner) const {
        std::string bound;
        if (const auto *constant = llvm::dyn_cast<clang::ConstantArrayType>(&array)) {
            bound = std::to_string(constant->getSize().getZExtValue());
        } else if (const auto *dependent = llvm::dyn_cast<clang::DependentSizedArrayType>(&array)) {
            if (dependent->getSizeExpr() == nullptr) {
                return print_fallback(type, inner);
            }
            bound = print_expression(*dependent->getSizeExpr());
        } else if (!llvm::isa<clang::IncompleteArrayType>(&array)) {
            return print_fallback(type, inner);
        }
        inner += "[" + bound + "]";
        // cv-qualifiers on an array type apply to its elements.
        return print(ctx_.getQualifiedType(array.getElementType(), quals), std::move(inner));
    }

    [[nodiscard]] std::string print_function(const clang::FunctionProtoType &function, std::string inner) const {
        std::string params;
        for (unsigned i = 0; i < function.getNumParams(); ++i) {
            if (i != 0) {
                params += ", ";
            }
            params += print(function.getParamType(i), {});
        }
        if (function.isVariadic()) {
            params += function.getNumParams() == 0 ? "..." : ", ...";
        }

        inner += "(" + params + ")";
        const clang::Qualifiers method_quals = function.getMethodQuals();
        if (!method_quals.empty()) {
            inner += ' ';
            inner += qualifier_text(method_quals);
        }
        switch (function.getRefQualifier()) {
        case clang::RQ_LValue: inner += " &"; break;
        case clang::RQ_RValue: inner += " &&"; break;
        case clang::RQ_None: break;
        }
        switch (function.getExceptionSpecType()) {
        case clang::EST_DynamicNone:
        case clang::EST_BasicNoexcept:
        case clang::EST_NoexceptTrue: inner += " noexcept"; break;
        case clang::EST_DependentNoexcept:
            if (const auto *expr = function.getNoexceptExpr()) {
                inner += " noexcept(" + print_expression(*expr) + ")";
            }
            break;
        default: break;
        }
        return print(function.getReturnType(), std::move(inner));
    }

    [[nodiscard]] std::string print_fallback(QualType type, const std::string &inner) const {
        std::string              text;
        llvm::raw_string_ostream os(text);
        type.print(os, policy_);
        os.flush();
        if (!inner.empty()) {
            text += ' ';
            text += inner;
        }
        return text;
    }

    // Generated mocks live in namespace gentest, where a spelling such as
    // `detail::kSlots` would find gentest::detail. Constant expressions are
    // therefore printed by value, and a reference to a namespace-scope or
    // static-member entity by its globally qualified name; anything else keeps
    // Clang's spelling.
    [[nodiscard]] std::string print_expression(const clang::Expr &expr) const {
        if (!expr.isValueDependent() && !expr.isInstantiationDependent() && expr.getType()->isIntegralType(ctx_)) {
            clang::Expr::EvalResult result;
            if (expr.EvaluateAsInt(result, ctx_) && result.Val.isInt()) {
                if (expr.getType()->isBooleanType()) {
                    return result.Val.getInt().getBoolValue() ? "true" : "false";
                }
                llvm::SmallString<32> digits;
                result.Val.getInt().toString(digits, 10);
                return std::string(digits);
            }
        }
        if (const auto *ref = llvm::dyn_cast<clang::DeclRefExpr>(expr.IgnoreParenImpCasts())) {
            const clang::NamedDecl *decl = ref->getDecl();
            if (const auto *spec = llvm::dyn_cast<clang::VarTemplateSpecializationDecl>(decl)) {
                decl = spec->getSpecializedTemplate();
            }
            if (!llvm::isa<clang::NonTypeTemplateParmDecl>(decl) && !decl->getDeclContext()->isFunctionOrMethod()) {
                if (auto name = print_named_decl(*decl)) {
                    if (ref->hasExplicitTemplateArgs()) {
                        std::vector<std::string> printed;
                        for (const auto &arg : ref->template_arguments()) {
                            append_template_argument(printed, arg.getArgument(), /*include_type=*/true);
                        }
                        *name += join_template_arguments(printed);
                    }
                    return std::move(*name);
                }
            }
        }
        // A variable template named with dependent arguments (`ns::flag<T>`).
        if (const auto *lookup = llvm::dyn_cast<clang::UnresolvedLookupExpr>(expr.IgnoreParenImpCasts());
            lookup != nullptr && lookup->getNumDecls() == 1 && lookup->hasExplicitTemplateArgs()) {
            const clang::NamedDecl *decl = (*lookup->decls_begin())->getUnderlyingDecl();
            if (llvm::isa<clang::VarTemplateDecl>(decl) && !decl->getDeclContext()->isFunctionOrMethod()) {
                if (auto name = print_named_decl(*decl)) {
                    std::vector<std::string> printed;
                    for (const auto &arg : lookup->template_arguments()) {
                        append_template_argument(printed, arg.getArgument(), /*include_type=*/true);
                    }
                    return *name + join_template_arguments(printed);
                }
            }
        }
        if (clang::Expr::EvalResult result;
            !expr.isValueDependent() && !expr.isInstantiationDependent() && expr.EvaluateAsConstantExpr(result, ctx_)) {
            const QualType type = expr.isGLValue() ? ctx_.getLValueReferenceType(expr.getType()) : expr.getType();
            if (auto value = print_value(result.Val, type)) {
                return std::move(*value);
            }
        }
        std::string              text;
        llvm::raw_string_ostream os(text);
        expr.printPretty(os, nullptr, policy_);
        os.flush();
        return text;
    }

    // Returns the `a::b::` scope of `decl` without the leading `::`, or
    // nullopt when the declaration cannot be named from the global namespace
    // (local classes, members of unnamed classes, ...). Anonymous namespaces
    // are skipped: their members are found through the enclosing namespace.
    [[nodiscard]] std::optional<std::string> print_scope(const clang::NamedDecl &decl) const {
        std::vector<std::string> parts;
        clang::DeclarationName   name_in_scope = decl.getDeclName();
        for (const clang::DeclContext *context = decl.getDeclContext(); context != nullptr; context = context->getParent()) {
            if (context->isTranslationUnit()) {
                break;
            }
            if (context->isFunctionOrMethod()) {
                return std::nullopt;
            }
            if (const auto *ns = llvm::dyn_cast<clang::NamespaceDecl>(context)) {
                if (ns->isAnonymousNamespace() || ns->isRedundantInlineQualifierFor(name_in_scope)) {
                    continue;
                }
                parts.push_back(ns->getName().str());
                name_in_scope = ns->getDeclName();
                continue;
            }
            if (const auto *record = llvm::dyn_cast<clang::CXXRecordDecl>(context)) {
                if (record->getIdentifier() == nullptr) {
                    return std::nullopt;
                }
                std::string part = record->getName().str();
                if (const auto *spec = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(record)) {
                    part += print_specialization_arguments(*spec);
                }
                parts.push_back(std::move(part));
                name_in_scope = record->getDeclName();
                continue;
            }
            if (context->isTransparentContext()) {
                continue;
            }
            if (const auto *enumeration = llvm::dyn_cast<clang::EnumDecl>(context)) {
                parts.push_back(enumeration->getName().str());
                name_in_scope = enumeration->getDeclName();
                continue;
            }
            return std::nullopt;
        }

        std::string scope;
        for (const auto &part : llvm::reverse(parts)) {
            scope += part;
            scope += "::";
        }
        return scope;
    }

    [[nodiscard]] std::optional<std::string> print_named_decl(const clang::NamedDecl &decl) const {
        if (decl.getIdentifier() == nullptr) {
            return std::nullopt;
        }
        auto scope = print_scope(decl);
        if (!scope) {
            return std::nullopt;
        }
        return "::" + *scope + decl.getName().str();
    }

    [[nodiscard]] std::optional<std::string> print_tag_decl(const clang::TagDecl &decl) const {
        if (decl.getIdentifier() == nullptr) {
            if (const auto *typedef_decl = decl.getTypedefNameForAnonDecl()) {
                return print_named_decl(*typedef_decl);
            }
            return std::nullopt;
        }
        auto name = print_named_decl(decl);
        if (!name) {
            return std::nullopt;
        }
        if (const auto *spec = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(&decl)) {
            *name += print_specialization_arguments(*spec);
        }
        return name;
    }

    [[nodiscard]] std::optional<std::string> print_template_name(clang::TemplateName name) const {
        const auto *decl = name.getAsTemplateDecl();
        if (decl == nullptr) {
            return std::nullopt;
        }
        if (llvm::isa<clang::TemplateTemplateParmDecl>(decl)) {
            if (decl->getIdentifier() == nullptr) {
                return std::nullopt;
            }
            return decl->getName().str();
        }
        if (decl->getDeclContext()->isDependentContext()) {
            return std::nullopt;
        }
        return print_named_decl(*decl);
    }

    // Arguments of an instantiated class template specialization. Trailing
    // arguments that only repeat the parameter's default are omitted, matching
    // Clang's own printing (`std::vector<int>` rather than spelling out the
    // allocator).
    [[nodiscard]] std::string print_specialization_arguments(const clang::ClassTemplateSpecializationDecl &spec) const {
        const llvm::ArrayRef<clang::TemplateArgument> args   = spec.getTemplateArgs().asArray();
        const clang::TemplateParameterList           *params = spec.getSpecializedTemplate()->getTemplateParameters();

        std::size_t count = args.size();
        while (count > 0) {
            const std::size_t index = count - 1;
            if (index >= params->size() ||
                !clang::isSubstitutedDefaultArgument(const_cast<clang::ASTContext &>(ctx_), args[index], params->getParam(index),
                                                     args.take_front(index), params->getDepth())) {
                break;
            }
            --count;
        }

        std::vector<std::string> printed;
        for (std::size_t i = 0; i < count; ++i) {
            const bool include_type = i >= params->size() ||
                                      clang::TemplateParameterList::shouldIncludeTypeForArgument(policy_, params, static_cast<unsigned>(i));
            append_template_argument(printed, args[i], include_type);
        }
        return join_template_arguments(printed);
    }

    [[nodiscard]] std::string print_written_template_arguments(llvm::ArrayRef<clang::TemplateArgument> args) const {
        std::vector<std::string> printed;
        for (const auto &arg : args) {
            append_template_argument(printed, arg, /*include_type=*/true);
        }
        return join_template_arguments(printed);
    }

    [[nodiscard]] static std::string join_template_arguments(const std::vector<std::string> &printed) {
        std::string text = "<";
        for (std::size_t i = 0; i < printed.size(); ++i) {
            if (i != 0) {
                text += ", ";
            }
            text += printed[i];
        }
        text += '>';
        return text;
    }

    void append_template_argument(std::vector<std::string> &out, const clang::TemplateArgument &arg, bool include_type) const {
        switch (arg.getKind()) {
        case clang::TemplateArgument::Null: return;
        case clang::TemplateArgument::Pack:
            for (const auto &element : arg.pack_elements()) {
                append_template_argument(out, element, include_type);
            }
            return;
        case clang::TemplateArgument::Type: out.push_back(print(arg.getAsType(), {})); return;
        case clang::TemplateArgument::NullPtr: out.emplace_back("nullptr"); return;
        case clang::TemplateArgument::Template:
            if (auto name = print_template_name(arg.getAsTemplate())) {
                out.push_back(std::move(*name));
                return;
            }
            break;
        case clang::TemplateArgument::TemplateExpansion:
            if (auto name = print_template_name(arg.getAsTemplateOrTemplatePattern())) {
                out.push_back(std::move(*name) + "...");
                return;
            }
            break;
        case clang::TemplateArgument::Declaration:
            if (auto name = print_declaration_argument(arg)) {
                out.push_back(std::move(*name));
                return;
            }
            break;
        case clang::TemplateArgument::Expression:
            if (const auto *expr = arg.getAsExpr(); expr != nullptr && !arg.isPackExpansion()) {
                out.push_back(print_expression(*expr));
                return;
            }
            break;
        case clang::TemplateArgument::Integral:
            if (const auto *enumeration = arg.getIntegralType()->getAs<clang::EnumType>()) {
                out.push_back(print_enum_value(*enumeration, arg.getAsIntegral()));
                return;
            }
            break;
        case clang::TemplateArgument::StructuralValue:
            if (auto value = print_value(arg.getAsStructuralValue(), arg.getStructuralValueType())) {
                out.push_back(std::move(*value));
                return;
            }
            break;
        }
        std::string              text;
        llvm::raw_string_ostream os(text);
        arg.print(policy_, os, include_type);
        os.flush();
        out.push_back(std::move(text));
    }

    [[nodiscard]] std::optional<std::string> print_declaration_argument(const clang::TemplateArgument &arg) const {
        const auto *decl = arg.getAsDecl();
        if (decl == nullptr) {
            return std::nullopt;
        }
        if (const auto *object = llvm::dyn_cast<clang::TemplateParamObjectDecl>(decl)) {
            return print_value(object->getValue(), object->getType());
        }
        auto name = print_named_decl(*decl);
        if (!name) {
            return std::nullopt;
        }
        // Reference parameters bind to the entity itself; pointer and
        // pointer-to-member parameters take its address.
        if (arg.getParamTypeForDecl()->isReferenceType()) {
            return name;
        }
        return "&" + *name;
    }

    [[nodiscard]] std::string print_enum_value(const clang::EnumType &enumeration, const llvm::APSInt &value) const {
        const auto *decl = enumeration.getDecl()->getDefinition();
        const auto  type = print(QualType(&enumeration, 0), {});
        if (decl != nullptr) {
            for (const auto *enumerator : decl->enumerators()) {
                if (llvm::APSInt::isSameValue(enumerator->getInitVal(), value) && enumerator->getIdentifier() != nullptr) {
                    return type + "::" + enumerator->getName().str();
                }
            }
        }
        llvm::SmallString<32> digits;
        value.toString(digits);
        return "static_cast<" + type + ">(" + std::string(digits) + ")";
    }

    // Spells a constant of type `type`, so that braces around it do not narrow.
    [[nodiscard]] std::optional<std::string> print_value(const clang::APValue &value, QualType type) const {
        type = ctx_.getCanonicalType(type).getUnqualifiedType();
        switch (value.getKind()) {
        case clang::APValue::Int:
            if (const auto *enumeration = type->getAs<clang::EnumType>()) {
                return print_enum_value(*enumeration, value.getInt());
            }
            if (type->isBooleanType()) {
                return value.getInt().getBoolValue() ? "true" : "false";
            }
            if (value.getInt().isRepresentableByInt64() && llvm::isInt<32>(value.getInt().getExtValue())) {
                return std::to_string(value.getInt().getExtValue());
            }
            return print_mock_integer(value.getInt());
        case clang::APValue::Float: {
            auto digits = print_mock_floating(value.getFloat(), type);
            if (digits && type->isSpecificBuiltinType(clang::BuiltinType::Float)) {
                *digits += 'F';
            }
            return digits;
        }
        case clang::APValue::LValue: return print_pointer_value(value, type);
        case clang::APValue::MemberPointer: {
            const auto *decl = value.getMemberPointerDecl();
            const auto  name = decl != nullptr ? print_named_decl(*decl) : std::optional<std::string>("nullptr");
            return name && decl != nullptr ? "&" + *name : name;
        }
        case clang::APValue::Array: return print_array_value(value, type);
        case clang::APValue::Struct:
        case clang::APValue::Union: return print_record_value(value, type);
        default: return std::nullopt;
        }
    }

    [[nodiscard]] QualType base_type(QualType object, const clang::CXXRecordDecl &base) const {
        const auto *record = object->getAsCXXRecordDecl();
        if (record != nullptr && record->hasDefinition()) {
            for (const auto &specifier : record->bases()) {
                const auto *candidate = specifier.getType()->getAsCXXRecordDecl();
                if (candidate != nullptr && candidate->getCanonicalDecl() == base.getCanonicalDecl()) {
                    return ctx_.getQualifiedType(specifier.getType().getUnqualifiedType(), object.getQualifiers());
                }
            }
        }
        return {};
    }

    // `&object.member[1]`, or the object itself for a reference.
    [[nodiscard]] std::optional<std::string> print_pointer_value(const clang::APValue &value, QualType type) const {
        if (value.isNullPointer()) {
            return "nullptr";
        }
        const auto *decl = value.getLValueBase().dyn_cast<const clang::ValueDecl *>();
        auto text = decl != nullptr && !llvm::isa<clang::TemplateParamObjectDecl>(decl) && value.hasLValuePath() ? print_named_decl(*decl)
                                                                                                                 : std::nullopt;
        if (!text) {
            return std::nullopt;
        }

        QualType                     object = decl->getType().getNonReferenceType();
        std::optional<std::uint64_t> past_the_end;
        for (const auto &entry : value.getLValuePath()) {
            if (const auto *array = object.isNull() ? nullptr : ctx_.getAsConstantArrayType(object)) {
                const std::uint64_t index = entry.getAsArrayIndex();
                object                    = array->getElementType();
                if (index == array->getSize().getZExtValue()) {
                    past_the_end = index;
                    break;
                }
                *text += "[" + std::to_string(index) + "]";
                continue;
            }
            const auto *declaration = entry.getAsBaseOrMember().getPointer();
            if (const auto *base = llvm::dyn_cast_or_null<clang::CXXRecordDecl>(declaration)) {
                object = base_type(object, *base);
                if (object.isNull()) {
                    return std::nullopt;
                }
                *text = "static_cast<" + print(ctx_.getLValueReferenceType(object), {}) + ">(" + *text + ")";
                continue;
            }
            const auto *member = llvm::dyn_cast_or_null<clang::FieldDecl>(declaration);
            if (member == nullptr) {
                return std::nullopt;
            }
            // Members of an anonymous union belong to the enclosing object.
            if (member->getIdentifier() != nullptr) {
                *text += "." + member->getName().str();
            }
            object = member->getType();
        }
        if (type->isReferenceType()) {
            return text;
        }
        if (past_the_end) {
            return *text + " + " + std::to_string(*past_the_end);
        }
        return "&" + *text + (value.isLValueOnePastTheEnd() ? " + 1" : "");
    }

    [[nodiscard]] std::optional<std::string> print_array_value(const clang::APValue &value, QualType type) const {
        const auto *array = ctx_.getAsArrayType(type);
        if (array == nullptr) {
            return std::nullopt;
        }
        const unsigned size    = value.getArraySize();
        const auto     element = [&](unsigned index) -> const clang::APValue     &{
            return index < value.getArrayInitializedElts() ? value.getArrayInitializedElt(index) : value.getArrayFiller();
        };

        // A class that stores text is often constructed from a string literal.
        const auto is_character = [&](unsigned index) { return element(index).isInt(); };
        if (array->getElementType()->isSpecificBuiltinType(clang::BuiltinType::Char_S) ||
            array->getElementType()->isSpecificBuiltinType(clang::BuiltinType::Char_U)) {
            if (size != 0 && is_character(size - 1) && element(size - 1).getInt().isZero()) {
                std::string text = "\"";
                for (unsigned i = 0; i + 1 < size; ++i) {
                    if (!is_character(i)) {
                        return std::nullopt;
                    }
                    const auto character = static_cast<unsigned char>(element(i).getInt().getExtValue());
                    const bool is_plain  = character >= ' ' && character <= '~' && character != '"' && character != '\\';
                    text += is_plain ? std::string(1, static_cast<char>(character)) : fmt::format("\\{:03o}", character);
                }
                return text + "\"";
            }
        }

        std::vector<std::string> parts;
        for (unsigned i = 0; i < size; ++i) {
            auto part = print_value(element(i), array->getElementType());
            if (!part) {
                return std::nullopt;
            }
            parts.push_back(std::move(*part));
        }
        return "{" + llvm::join(parts, ", ") + "}";
    }

    [[nodiscard]] std::optional<std::string> print_record_value(const clang::APValue &value, QualType type) const {
        const auto *record = type->getAsCXXRecordDecl();
        if (record == nullptr) {
            return std::nullopt;
        }

        std::vector<std::string> parts;
        const auto               append = [&](const clang::APValue &member, QualType member_type, std::string_view designator = {}) {
            const auto part = print_value(member, member_type);
            parts.push_back(part ? fmt::format("{}{}", designator, *part) : std::string{});
            return part.has_value();
        };
        if (value.isUnion()) {
            const auto *member = value.getUnionField();
            if (member != nullptr && !append(value.getUnionValue(), member->getType(), fmt::format(".{} = ", member->getNameAsString()))) {
                return std::nullopt;
            }
        } else {
            unsigned index = 0;
            for (const auto &base : record->bases()) {
                if (!append(value.getStructBase(index++), base.getType())) {
                    return std::nullopt;
                }
            }
            for (const auto *member : record->fields()) {
                if (!member->isUnnamedBitField() && !append(value.getStructField(member->getFieldIndex()), member->getType())) {
                    return std::nullopt;
                }
            }
        }
        // An anonymous union or struct is initialized by the braces alone.
        return print_tag_decl(*record).value_or("") + "{" + llvm::join(parts, ", ") + "}";
    }

    const clang::ASTContext &ctx_;
    MockTypeSpelling         spelling_;
    clang::PrintingPolicy    policy_;
    const clang::Module     *module_unit_;
};

} // namespace

std::string print_mock_type(clang::QualType type, const clang::ASTContext &ctx, MockTypeSpelling spelling, std::string_view declarator) {
    return GlobalTypePrinter(ctx, spelling).print_with_declarator(type, std::string(declarator));
}

std::optional<std::string> print_mock_declaration_name(const clang::NamedDecl &decl, const clang::ASTContext &ctx) {
    return GlobalTypePrinter(ctx, MockTypeSpelling::Canonical).print_declaration_name(decl);
}

std::string print_mock_template_argument(const clang::TemplateArgument &argument, const clang::ASTContext &ctx) {
    return GlobalTypePrinter(ctx, MockTypeSpelling::AsWritten).print_argument(argument);
}

std::string print_mock_type_constraint(const clang::TypeConstraint &constraint, const clang::ASTContext &ctx) {
    std::vector<clang::TemplateArgument> arguments;
    if (const auto *written = constraint.getTemplateArgsAsWritten()) {
        for (const auto &argument : written->arguments()) {
            arguments.push_back(argument.getArgument());
        }
    }
    return GlobalTypePrinter(ctx, MockTypeSpelling::AsWritten).print_constraint(*constraint.getNamedConcept(), arguments);
}

std::string mock_template_parameter_name(unsigned index) { return fmt::format("gentest_tparam_{}_", index); }

bool can_print_mock_type(clang::QualType type, const clang::ASTContext &ctx, MockTypeSpelling spelling, bool derives_from_target,
                         const clang::Module *module_unit) {
    return GlobalTypePrinter(ctx, spelling, module_unit).can_print(type, derives_from_target);
}

bool can_name_in_mock(const clang::NamedDecl &decl, const clang::ASTContext &ctx, bool derives_from_target,
                      const clang::Module *module_unit) {
    return GlobalTypePrinter(ctx, MockTypeSpelling::Canonical, module_unit).can_name(decl, derives_from_target);
}

std::optional<std::string> print_mock_integer(const llvm::APSInt &value) {
    if (value.isUnsigned()) {
        return value.getActiveBits() <= 64 ? std::optional(std::to_string(value.getZExtValue()) + "ULL") : std::nullopt;
    }
    if (value.getSignificantBits() > 64) {
        return std::nullopt;
    }
    // The literal without its sign would not fit.
    const auto number = value.getSExtValue();
    return number == INT64_MIN ? "-9223372036854775807LL - 1" : std::to_string(number) + "LL";
}

std::optional<std::string> print_mock_floating(const llvm::APFloat &value, clang::QualType type) {
    const auto *builtin = type->getAs<clang::BuiltinType>();
    if (!value.isFinite() || builtin == nullptr || builtin->getKind() == clang::BuiltinType::Float128 ||
        builtin->getKind() == clang::BuiltinType::Ibm128) {
        return std::nullopt;
    }
    char           digits[80]; // NOLINT(modernize-avoid-c-arrays): required by APFloat
    const unsigned length = value.convertToHexString(digits, 0, false, llvm::APFloat::rmNearestTiesToEven);
    return std::string(digits, length) + (builtin->getKind() == clang::BuiltinType::LongDouble ? "L" : "");
}

} // namespace gentest::codegen
