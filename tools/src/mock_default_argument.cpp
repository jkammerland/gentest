#include "mock_default_argument.hpp"

#include "mock_type_printer.hpp"

#include <algorithm>
#include <clang/AST/ASTConcept.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ExprConcepts.h>
#include <clang/AST/PrettyPrinter.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/TypeLoc.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Basic/TargetInfo.h>
#include <clang/Basic/Version.h>
#include <clang/Lex/Lexer.h>
#include <clang/Sema/EnterExpressionEvaluationContext.h>
#include <clang/Sema/Sema.h>
#include <clang/Sema/Template.h>
#include <cstddef>
#include <cstdint>
#include <fmt/format.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/Support/Casting.h>
#include <llvm/Support/raw_ostream.h>
#include <string_view>
#include <utility>
#include <vector>

namespace gentest::codegen {
namespace {

using namespace clang;

struct TextReplacement {
    std::size_t offset = 0;
    std::size_t length = 0;
    std::string text;
};

// Collects the string literals that `#x` in a macro makes of its arguments.
class StringizedTextFinder : public RecursiveASTVisitor<StringizedTextFinder> {
  public:
    explicit StringizedTextFinder(const ASTContext &ctx) : sm_(ctx.getSourceManager()), lang_opts_(ctx.getLangOpts()) {}

    // RecursiveASTVisitor dispatch requires this exact callback name.
    // NOLINTNEXTLINE(bugprone-derived-method-shadowing-base-method)
    bool VisitStringLiteral(StringLiteral *literal) {
        for (unsigned i = 0; i < literal->getNumConcatenated(); ++i) {
            const SourceLocation token = sm_.getSpellingLoc(literal->getStrTokenLoc(i));
            if (sm_.isWrittenInScratchSpace(token)) {
                text += Lexer::getSpelling(token, buffer_, sm_, lang_opts_);
            }
        }
        return true;
    }

    std::string text;

  private:
    const SourceManager  &sm_;
    const LangOptions    &lang_opts_;
    llvm::SmallString<64> buffer_;
};

// Rewrites the source text of one default argument.
class DefaultArgumentPrinter : public RecursiveASTVisitor<DefaultArgumentPrinter> {
  public:
    DefaultArgumentPrinter(const ParmVarDecl &param, const ASTContext &ctx, bool derives_from_target)
        : param_(param), ctx_(ctx), sm_(ctx.getSourceManager()), lang_opts_(ctx.getLangOpts()), derives_from_target_(derives_from_target) {}

    [[nodiscard]] std::optional<std::string> print(const Expr &expr) {
        if (auto text = rewrite_text(expr)) {
            return text;
        }

        // A name in the body of a macro cannot be rewritten in place.
        if (const auto *ref = llvm::dyn_cast<DeclRefExpr>(expr.IgnoreParenImpCasts()); ref != nullptr && !ref->hasExplicitTemplateArgs()) {
            if (auto name = print_name(*ref->getDecl())) {
                return name;
            }
        }
        const QualType type = param_.getType();
        if (type->isLValueReferenceType() && !type->getPointeeType().isConstQualified()) {
            return std::nullopt;
        }
        return print_value(expr);
    }

    // RecursiveASTVisitor dispatch requires these exact callback names.
    // NOLINTBEGIN(bugprone-derived-method-shadowing-base-method)
    bool TraverseDeclRefExpr(DeclRefExpr *expr) {
        rewrite_name(*expr);
        for (const auto &argument : expr->template_arguments()) {
            TraverseTemplateArgumentLoc(argument);
        }
        return true;
    }

    // A call in a template whose overload depends on the arguments.
    bool TraverseUnresolvedLookupExpr(UnresolvedLookupExpr *expr) {
        if (expr->getNumDecls() != 0) {
            const NamedDecl &decl = *(*expr->decls_begin())->getUnderlyingDecl();
            if (auto name = print_name(decl)) {
                replace_name(name_range(expr->getQualifierLoc(), expr->getNameInfo()), *name);
            } else {
                failed_ = true;
            }
        }
        for (const auto &argument : expr->template_arguments()) {
            TraverseTemplateArgumentLoc(argument);
        }
        return true;
    }

    // `Traits<T>::value` in a template.
    bool TraverseDependentScopeDeclRefExpr(DependentScopeDeclRefExpr *expr) {
        const NestedNameSpecifierLoc qualifier = expr->getQualifierLoc();
#if CLANG_VERSION_MAJOR >= 22
        const TypeLoc scope = qualifier.getAsTypeLoc();
#else
        const TypeLoc scope = qualifier.getTypeLoc();
#endif
        if (scope.isNull()) {
            failed_ = true;
            return true;
        }
        if (auto type = print_type(scope.getType())) {
            replace(qualifier.getSourceRange(), *type + "::", *type);
        } else {
            failed_ = true;
        }
        for (const auto &argument : expr->template_arguments()) {
            TraverseTemplateArgumentLoc(argument);
        }
        return true;
    }

    // `Small<T>` as a value, a constraint or the requirement of an expression.
    bool TraverseConceptReference(ConceptReference *reference) {
        if (auto name = print_name(*reference->getNamedConcept())) {
            replace_name(name_range(reference->getNestedNameSpecifierLoc(), reference->getConceptNameInfo()), *name);
        } else {
            failed_ = true;
        }
        if (const auto *arguments = reference->getTemplateArgsAsWritten()) {
            for (const auto &argument : arguments->arguments()) {
                TraverseTemplateArgumentLoc(argument);
            }
        }
        return true;
    }

    // A requirement that fails is an error outside of a template, and only the
    // parameters of the member template are left here.
    bool TraverseRequiresExpr(RequiresExpr *expr) {
        const bool fails = std::ranges::any_of(
            expr->getRequirements(), [](const auto *requirement) { return !requirement->isDependent() && !requirement->isSatisfied(); });
        if (fails || !expr->isValueDependent()) {
            replace(expr->getSourceRange(), fails ? "false" : "true");
            return true;
        }
        return RecursiveASTVisitor::TraverseRequiresExpr(expr);
    }

    // `typename T::type;` in a requires-expression.
    bool TraverseConceptTypeRequirement(concepts::TypeRequirement *requirement) {
        const TypeLoc loc = requirement->getType()->getTypeLoc();
        if (auto text = print_type(loc.getType())) {
            replace(loc.getSourceRange(), text->starts_with("typename ") ? *text : "typename ::std::type_identity_t<" + *text + ">");
        } else {
            failed_ = true;
        }
        return true;
    }

    // Argument-dependent lookup finds the operator, which is not written as a name.
    bool TraverseCXXOperatorCallExpr(CXXOperatorCallExpr *expr) {
        for (Expr *argument : expr->arguments()) {
            TraverseStmt(argument);
        }
        return true;
    }

    // The suffix is only visible through a using-directive.
    bool TraverseUserDefinedLiteral(UserDefinedLiteral *expr) {
        if (auto call = print_literal_call(*expr)) {
            replace(expr->getSourceRange(), std::move(*call));
        } else {
            failed_ = true;
        }
        return true;
    }

    // Parameters of an instantiated class template.
    bool TraverseSubstNonTypeTemplateParmExpr(SubstNonTypeTemplateParmExpr *expr) {
        if (auto value = print_value(*expr->getReplacement())) {
            replace(expr->getNameLoc(), std::move(*value));
        } else {
            failed_ = true;
        }
        return true;
    }

    bool TraverseSizeOfPackExpr(SizeOfPackExpr *expr) {
        if (!expr->isValueDependent()) {
            replace(expr->getSourceRange(), std::to_string(expr->getPackLength()));
        }
        return true;
    }

    // `object.Base::member` is looked up in the object.
    bool TraverseNestedNameSpecifierLoc(NestedNameSpecifierLoc /*qualifier*/) { return true; }

    // LLVM 22 added the second parameter.
    bool TraverseTypeLoc(TypeLoc loc, bool /*traverse_qualifier*/ = true) {
        const bool needs_simple_type = std::exchange(needs_simple_type_, false);
        if (loc.isNull()) {
            return true;
        }
        loc = loc.getUnqualifiedLoc();
        if (loc.getAs<PointerTypeLoc>() || loc.getAs<ReferenceTypeLoc>() || loc.getAs<ArrayTypeLoc>() || loc.getAs<FunctionTypeLoc>() ||
            loc.getAs<ParenTypeLoc>() || loc.getAs<PackExpansionTypeLoc>() || loc.getAs<DecltypeTypeLoc>()) {
            return RecursiveASTVisitor::TraverseTypeLoc(loc);
        }
        if (const auto placeholder = loc.getAs<AutoTypeLoc>()) {
            return !placeholder.isConstrained() || TraverseConceptReference(placeholder.getConceptReference());
        }
        if (loc.getAs<BuiltinTypeLoc>()) {
            return true;
        }

        // `Box{1}` leaves the arguments of the class template to deduction.
        TypeLoc named = loc;
#if CLANG_VERSION_MAJOR < 22
        // A qualified name, as in `std::pair{1, 2}`, is a type around the one it names.
        if (const auto elaborated = loc.getAs<ElaboratedTypeLoc>()) {
            named = elaborated.getNamedTypeLoc();
        }
#endif
        if (const auto deduced = named.getAs<DeducedTemplateSpecializationTypeLoc>()) {
            const TemplateDecl *templ = deduced.getTypePtr()->getTemplateName().getAsTemplateDecl();
            if (auto name = templ != nullptr ? print_name(*templ) : std::nullopt) {
                replace_name(loc.getSourceRange(), *name);
            } else {
                failed_ = true;
            }
            return true;
        }

        const QualType type = loc.getType();
        if (loc.getAs<TemplateTypeParmTypeLoc>()) {
            return true;
        }
        if (const auto *tag = type->getAsTagDecl(); tag != nullptr && tag->getParentFunctionOrMethod() != nullptr) {
            return true;
        }
        if (auto text = print_type(type, needs_simple_type)) {
            const std::string name = print_written_name(*type).value_or(*text);
            replace(loc.getSourceRange(), std::move(*text), name);
        } else {
            failed_ = true;
        }
        return true;
    }

    // `T(x)` and `T{x}` accept only a single name as the type.
    bool VisitCXXFunctionalCastExpr(CXXFunctionalCastExpr * /*expr*/) { return needs_simple_type_ = true; }
    bool VisitCXXTemporaryObjectExpr(CXXTemporaryObjectExpr * /*expr*/) { return needs_simple_type_ = true; }
    bool VisitCXXScalarValueInitExpr(CXXScalarValueInitExpr * /*expr*/) { return needs_simple_type_ = true; }
    bool VisitCXXUnresolvedConstructExpr(CXXUnresolvedConstructExpr * /*expr*/) { return needs_simple_type_ = true; }

    bool VisitUnaryOperator(UnaryOperator *expr) {
        if (expr->getOpcode() == UO_AddrOf) {
            address_operand_ = expr->getSubExpr()->IgnoreParens();
        }
        return true;
    }
    // NOLINTEND(bugprone-derived-method-shadowing-base-method)

  private:
    [[nodiscard]] std::optional<std::string> rewrite_text(const Expr &expr) {
        const CharSourceRange range = file_range(expr.getSourceRange());
        if (range.isInvalid()) {
            return std::nullopt;
        }
        file_       = sm_.getFileID(range.getBegin());
        text_begin_ = sm_.getFileOffset(range.getBegin());
        text_end_   = sm_.getFileOffset(range.getEnd());

        // Clang counts the `=` in `= {}` as a part of a constructor call.
        llvm::StringRef raw = Lexer::getSourceText(range, sm_, lang_opts_);
        if (raw.consume_front("=")) {
            text_begin_ += 1;
        }
        StringizedTextFinder stringized(ctx_);
        stringized.TraverseStmt(const_cast<Expr *>(&expr));
        stringized_ = std::move(stringized.text);
        TraverseStmt(const_cast<Expr *>(&expr));
        if (failed_ || raw.empty()) {
            return std::nullopt;
        }

        // Clang visits both forms of an initializer list, so a name can be
        // recorded twice.
        std::ranges::sort(replacements_, {}, &TextReplacement::offset);
        std::string text;
        std::size_t end = 0;
        for (std::size_t i = 0; i < replacements_.size(); ++i) {
            const auto &[offset, length, replacement] = replacements_[i];
            if (offset < end) {
                if (offset == replacements_[i - 1].offset && length == replacements_[i - 1].length) {
                    continue;
                }
                return std::nullopt;
            }
            text += raw.substr(end, offset - end);
            text += replacement;
            end = offset + length;
        }
        text += raw.substr(end);
        return llvm::StringRef(text).trim().str();
    }

    // The range is invalid when only a part of a macro body is selected.
    [[nodiscard]] CharSourceRange file_range(SourceRange range) const {
        return Lexer::makeFileCharRange(CharSourceRange::getTokenRange(range), sm_, lang_opts_);
    }

    void replace_name(SourceRange range, const std::string &name) { replace(range, name, name); }

    // `name` is the global spelling of the name in `range`. It is empty when the
    // text stands for a value.
    void replace(SourceRange range, std::string text, llvm::StringRef name = {}) {
        const CharSourceRange written = file_range(range);
        if (written.isInvalid()) {
            failed_ = failed_ || !is_found_as_written(range.getBegin(), name);
            return;
        }
        const std::size_t begin = sm_.getFileOffset(written.getBegin());
        const std::size_t end   = sm_.getFileOffset(written.getEnd());
        if (sm_.getFileID(written.getBegin()) != file_ || begin < text_begin_ || end > text_end_) {
            failed_ = true;
            return;
        }

        // A comma would split the argument of a macro, and a macro that turns
        // its argument into a string would see the new text.
        const llvm::StringRef original = Lexer::getSourceText(written, sm_, lang_opts_);
        if (range.getBegin().isMacroID() && text != original && (text.find(',') != std::string::npos || is_stringized(range.getBegin()))) {
            const SourceLocation expansion = sm_.getExpansionLoc(range.getBegin());
            if (sm_.getFileID(expansion) == file_ && sm_.getFileOffset(expansion) >= text_begin_ && sm_.getFileOffset(expansion) < begin) {
                failed_ = failed_ || !is_found_as_written(range.getBegin(), name);
                return;
            }
        }
        replacements_.push_back({.offset = begin - text_begin_, .length = end - begin, .text = std::move(text)});
    }

    [[nodiscard]] llvm::StringRef spelling(SourceLocation begin, llvm::SmallVectorImpl<char> &buffer) const {
        return Lexer::getSpelling(sm_.getSpellingLoc(begin), buffer, sm_, lang_opts_);
    }

    [[nodiscard]] bool is_stringized(SourceLocation begin) const {
        llvm::SmallString<32> buffer;
        return llvm::StringRef(stringized_).contains(spelling(begin, buffer));
    }

    // A macro can keep the name that starts at `begin` when code in the mock
    // finds the same declaration: a member of the target, or one from the global
    // namespace that no name in `namespace gentest` hides.
    [[nodiscard]] bool is_found_as_written(SourceLocation begin, llvm::StringRef name) const {
        llvm::SmallString<32> buffer;
        const llvm::StringRef token = spelling(begin, buffer);
        if (name.empty() || token == "::") {
            return !name.empty();
        }
        const DeclarationName first = &ctx_.Idents.get(token);
        const auto            finds = [&](const DeclContext &scope) {
            return std::ranges::any_of(scope.lookup(first), [&](const NamedDecl *found) {
                const auto     *alias    = llvm::dyn_cast<NamespaceAliasDecl>(found);
                const auto      resolved = print_name(alias != nullptr ? *alias->getNamespace() : *found->getUnderlyingDecl());
                llvm::StringRef rest     = name;
                return resolved && rest.consume_front(*resolved) && (rest.empty() || rest.starts_with("::") || rest.starts_with("<"));
            });
        };

        if (const auto *method = llvm::dyn_cast<CXXMethodDecl>(param_.getDeclContext()); method != nullptr && derives_from_target_) {
            const CXXRecordDecl &owner = *method->getParent();
            if (finds(owner) || !owner.forallBases([&](const CXXRecordDecl *base) { return !finds(*base); })) {
                return true;
            }
        }
        const auto &global  = *ctx_.getTranslationUnitDecl();
        const auto  gentest = global.lookup(&ctx_.Idents.get("gentest"));
        return finds(global) && std::ranges::none_of(gentest, [&](const NamedDecl *found) {
                   const auto *hiding = llvm::dyn_cast<NamespaceDecl>(found);
                   return hiding != nullptr && !hiding->lookup(first).empty();
               });
    }

    [[nodiscard]] static SourceRange name_range(NestedNameSpecifierLoc qualifier, const DeclarationNameInfo &name) {
        return {qualifier ? qualifier.getBeginLoc() : name.getBeginLoc(), name.getEndLoc()};
    }

    void rewrite_name(const DeclRefExpr &expr) {
        const ValueDecl &decl = *expr.getDecl();
        if (llvm::isa<NonTypeTemplateParmDecl>(decl) || decl.getParentFunctionOrMethod() != nullptr) {
            return;
        }
        if (const auto *function = llvm::dyn_cast<FunctionDecl>(&decl); function != nullptr && function->isImplicit()) {
            return;
        }

        // A pointer to a protected member must name the class of the mock.
        if (&expr == address_operand_ && decl.isCXXInstanceMember() && decl.getAccess() == AS_protected) {
            failed_ = true;
            return;
        }

        const SourceRange range = name_range(expr.getQualifierLoc(), expr.getNameInfo());
        if (auto name = print_name(decl)) {
            replace_name(range, *name);
            return;
        }
        auto value = &expr != address_operand_ && !expr.hasExplicitTemplateArgs() ? print_value(expr) : std::nullopt;
        if (value) {
            replace(range, std::move(*value));
        } else {
            failed_ = true;
        }
    }

    [[nodiscard]] std::optional<std::string> print_name(const NamedDecl &decl) const {
        return is_accessible(decl) ? print_mock_declaration_name(decl, ctx_) : std::nullopt;
    }

    [[nodiscard]] std::optional<std::string> print_type(QualType type, bool needs_simple_type = false) const {
        if (type->isDependentType()) {
            const auto         *alias          = type->getAs<TypedefType>();
            const auto         *specialization = type->getAs<TemplateSpecializationType>();
            const TemplateDecl *templ = specialization != nullptr ? specialization->getTemplateName().getAsTemplateDecl() : nullptr;
            if ((alias != nullptr && !is_accessible(*alias->getDecl())) || (templ != nullptr && !is_accessible(*templ))) {
                return std::nullopt;
            }
            return print_mock_type(type, ctx_, MockTypeSpelling::AsWritten);
        }

        type = ctx_.getCanonicalType(type);
        if (!is_accessible(type)) {
            return std::nullopt;
        }
        if (needs_simple_type) {
            type = type.getUnqualifiedType();
        }

        // An alias can stand for `const int`, `int *` or `unsigned long`.
        std::string text    = print_mock_type(type, ctx_, MockTypeSpelling::Canonical);
        const bool  is_name = type->isRecordType() || type->isEnumeralType() ||
                              (type->isBuiltinType() && (!needs_simple_type || text.find(' ') == std::string::npos));
        return is_name && !type.hasQualifiers() ? text : "::std::type_identity_t<" + text + ">";
    }

    // The name of the alias or template that `type` is written with.
    [[nodiscard]] std::optional<std::string> print_written_name(const Type &type) const {
        if (const auto *alias = type.getAs<TypedefType>()) {
            return print_name(*alias->getDecl());
        }
        const auto *specialization = type.getAs<TemplateSpecializationType>();
        const auto *templ          = specialization != nullptr ? specialization->getTemplateName().getAsTemplateDecl() : nullptr;
        return templ != nullptr ? print_name(*templ) : std::nullopt;
    }

    [[nodiscard]] bool is_accessible(const NamedDecl &decl) const { return can_name_in_mock(decl, ctx_, derives_from_target_); }

    [[nodiscard]] bool is_accessible(QualType type) const {
        return can_print_mock_type(type, ctx_, MockTypeSpelling::Canonical, derives_from_target_);
    }

    // Spells the value of a constant expression.
    [[nodiscard]] std::optional<std::string> print_value(const Expr &expr) const {
        const QualType type = ctx_.getCanonicalType(expr.getType()).getUnqualifiedType();
        if (expr.isInstantiationDependent() || !type->isScalarType()) {
            return std::nullopt;
        }
        Expr::EvalResult result;
        if (!expr.EvaluateAsRValue(result, ctx_) || result.HasSideEffects) {
            return std::nullopt;
        }
        if (type->isBooleanType() && result.Val.isInt()) {
            return result.Val.getInt().getBoolValue() ? "true" : "false";
        }
        if ((result.Val.isLValue() && result.Val.isNullPointer()) || type->isNullPtrType()) {
            return "nullptr";
        }
        const auto name = print_type(type);
        if (!name) {
            return std::nullopt;
        }

        // C headers convert numbers to pointers, as in `((HANDLE)-1)`.
        if (result.Val.isLValue() && result.Val.getLValueBase().isNull() && type->isPointerType()) {
            const auto address = static_cast<std::uint64_t>(result.Val.getLValueOffset().getQuantity());
            return ctx_.getTypeSize(type) > 32 ? fmt::format("reinterpret_cast<{}>({}ULL)", *name, address)
                                               : fmt::format("reinterpret_cast<{}>({}U)", *name, static_cast<std::uint32_t>(address));
        }

        std::optional<std::string> literal;
        if (result.Val.isInt()) {
            const llvm::APSInt &value = result.Val.getInt();
            if (type == ctx_.IntTy && value.isNonNegative()) {
                return std::to_string(value.getZExtValue());
            }
            literal = print_mock_integer(value);
        } else if (result.Val.isFloat()) {
            literal = print_mock_floating(result.Val.getFloat(), type);
        }
        if (!literal) {
            return std::nullopt;
        }
        return fmt::format("static_cast<{}>({})", *name, *literal);
    }

    [[nodiscard]] std::optional<std::string> print_literal_call(const UserDefinedLiteral &literal) const {
        const FunctionDecl *callee = literal.getDirectCallee();
        auto                name   = callee != nullptr ? print_name(*callee) : std::nullopt;
        if (!name) {
            return std::nullopt;
        }
        const std::string call = callable_literal_operator(*callee, *name);
        if (literal.getLiteralOperatorKind() == UserDefinedLiteral::LOK_Template) {
            const auto arguments = print_literal_template_arguments(literal, *callee);
            return arguments ? std::optional(finish_literal_call(call + *arguments + "()")) : std::nullopt;
        }

        // Clang keeps the literal without its suffix, and the length of a string.
        std::string              text = call + "(";
        llvm::raw_string_ostream out(text);
        for (unsigned i = 0; i < literal.getNumArgs(); ++i) {
            out << (i != 0 ? ", " : "");
            literal.getArg(i)->IgnoreImpCasts()->printPretty(out, nullptr, PrintingPolicy(lang_opts_));
        }
        out << ")";
        out.flush();
        return finish_literal_call(std::move(text));
    }

    // MSVC cannot parse a qualified literal operator inside a class, so a mock
    // for its target calls the operator through a using-declaration.
    [[nodiscard]] bool wraps_literal_calls() const { return ctx_.getTargetInfo().getTriple().isWindowsMSVCEnvironment(); }

    [[nodiscard]] std::string callable_literal_operator(const FunctionDecl &callee, const std::string &name) const {
        return wraps_literal_calls() ? fmt::format("[]() -> decltype(auto) {{ using {}; return {}", name, callee.getNameAsString()) : name;
    }

    [[nodiscard]] std::string finish_literal_call(std::string call) const {
        return wraps_literal_calls() ? std::move(call) + "; }()" : std::move(call);
    }

    [[nodiscard]] std::optional<std::string> print_literal_template_arguments(const UserDefinedLiteral &literal,
                                                                              const FunctionDecl       &callee) const {
        const auto *arguments = callee.getTemplateSpecializationArgs();
        if (arguments == nullptr || arguments->size() != 1) {
            return std::nullopt;
        }
        // `template <char... Digits>` receives the characters of a number.
        if (const auto &argument = arguments->get(0); argument.getKind() == TemplateArgument::Pack) {
            std::string text = "<";
            for (const auto &element : argument.pack_elements()) {
                if (element.getKind() != TemplateArgument::Integral) {
                    return std::nullopt;
                }
                const auto character = static_cast<char>(element.getAsIntegral().getExtValue());
                text += fmt::format("{}'{}{}'", text.size() > 1 ? ", " : "", character == '\'' ? "\\" : "", character);
            }
            return text + ">";
        }
        // `template <Text text>` receives the string.
        const CharSourceRange range = file_range(literal.getSourceRange());
        llvm::StringRef       text  = Lexer::getSourceText(range, sm_, lang_opts_);
        if (!text.contains('"') || !text.consume_back(literal.getUDSuffix()->getName())) {
            return std::nullopt;
        }
        return "<" + text.str() + ">";
    }

    const ParmVarDecl           &param_;
    const ASTContext            &ctx_;
    const SourceManager         &sm_;
    const LangOptions           &lang_opts_;
    bool                         derives_from_target_;
    FileID                       file_;
    std::size_t                  text_begin_ = 0;
    std::size_t                  text_end_   = 0;
    std::string                  stringized_;
    const Expr                  *address_operand_   = nullptr;
    bool                         needs_simple_type_ = false;
    bool                         failed_            = false;
    std::vector<TextReplacement> replacements_;
};

// Hides the errors of a default argument that no call uses.
class DiagnosticSuppressor {
  public:
    explicit DiagnosticSuppressor(DiagnosticsEngine &diagnostics)
        : diagnostics_(diagnostics), previous_(diagnostics.getSuppressAllDiagnostics()) {
        diagnostics_.setSuppressAllDiagnostics(true);
    }
    DiagnosticSuppressor(const DiagnosticSuppressor &)            = delete;
    DiagnosticSuppressor &operator=(const DiagnosticSuppressor &) = delete;
    ~DiagnosticSuppressor() { diagnostics_.setSuppressAllDiagnostics(previous_); }

  private:
    DiagnosticsEngine &diagnostics_;
    bool               previous_;
};

// Finds `requires Small<U>;` in a requires-expression. Clang gives it a value
// even when only the arguments of the enclosing class template are known.
class NestedRequirementFinder : public RecursiveASTVisitor<NestedRequirementFinder> {
  public:
    // RecursiveASTVisitor dispatch requires this exact callback name.
    // NOLINTNEXTLINE(bugprone-derived-method-shadowing-base-method)
    bool TraverseConceptNestedRequirement(concepts::NestedRequirement *requirement) {
        return !(found = found || requirement->isDependent());
    }

    bool found = false;
};

// Substitutes the arguments of the enclosing class template into the default
// argument of a member template, whose own parameters stay as they are.
[[nodiscard]] const Expr *substitute_class_arguments(ParmVarDecl &param, CXXMethodDecl &method, Sema &sema) {
    const auto             *templ   = method.getDescribedFunctionTemplate();
    const auto             *pattern = templ != nullptr ? templ->getInstantiatedFromMemberTemplate() : nullptr;
    NestedRequirementFinder nested;
    nested.TraverseStmt(param.getUninstantiatedDefaultArg());
    if (pattern == nullptr || nested.found) {
        return nullptr;
    }

    const auto                             arguments = sema.getTemplateInstantiationArgs(method.getParent());
    const Sema::ContextRAII                context(sema, &method);
    const EnterExpressionEvaluationContext evaluation(sema, Sema::ExpressionEvaluationContext::PotentiallyEvaluatedIfUsed, &param);
    const Sema::InstantiatingTemplate      instantiation(sema, param.getLocation(), &param, arguments.getInnermost());
    if (instantiation.isInvalid()) {
        return nullptr;
    }

    // The default argument can name parameters, as in `decltype(value){}`.
    LocalInstantiationScope scope(sema);
    unsigned                index = 0;
    for (const ParmVarDecl *written : pattern->getTemplatedDecl()->parameters()) {
        if (written->isParameterPack()) {
            if (const auto count = sema.getNumArgumentsInExpansion(written->getType(), arguments)) {
                scope.MakeInstantiatedLocalArgPack(written);
                for (unsigned i = 0; i < *count; ++i) {
                    scope.InstantiatedLocalPackArg(written, method.getParamDecl(index++));
                }
                continue;
            }
        }
        scope.InstantiatedLocal(written, method.getParamDecl(index++));
    }
    const ExprResult result = sema.SubstExpr(param.getUninstantiatedDefaultArg(), arguments);
    return result.isInvalid() ? nullptr : result.get();
}

// Clang instantiates the default arguments of class template members only when
// a call uses them. Returns nothing for one that no call can use.
[[nodiscard]] const Expr *resolve_default_argument(const ParmVarDecl &param, Sema *sema) {
    if (!param.hasUninstantiatedDefaultArg()) {
        return param.getDefaultArg();
    }
    auto *method = const_cast<CXXMethodDecl *>(llvm::dyn_cast<CXXMethodDecl>(param.getDeclContext()));
    if (method == nullptr || sema == nullptr) {
        return nullptr;
    }

    auto                      &written = const_cast<ParmVarDecl &>(param);
    const DiagnosticSuppressor suppressor(sema->getDiagnostics());
    if (method->isDependentContext()) {
        return substitute_class_arguments(written, *method, *sema);
    }
    return sema->InstantiateDefaultArgument(method->getLocation(), method, &written) ? nullptr : param.getDefaultArg();
}

} // namespace

std::optional<std::string> print_mock_default_argument(const ParmVarDecl &param, const ASTContext &ctx, bool derives_from_target,
                                                       Sema *sema) {
    const Expr *expr = resolve_default_argument(param, sema);
    return expr != nullptr ? DefaultArgumentPrinter(param, ctx, derives_from_target).print(*expr) : std::nullopt;
}

} // namespace gentest::codegen
