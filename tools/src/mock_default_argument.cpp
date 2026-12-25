#include "mock_default_argument.hpp"

#include "mock_type_printer.hpp"

#include <algorithm>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/PrettyPrinter.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/TypeLoc.h>
#include <clang/Basic/CharInfo.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Basic/Version.h>
#include <clang/Lex/Lexer.h>
#include <cstddef>
#include <cstdint>
#include <fmt/format.h>
#include <llvm/ADT/APFloat.h>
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
                replace(name_range(expr->getQualifierLoc(), expr->getNameInfo()), std::move(*name));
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
            replace(qualifier.getSourceRange(), *type + "::");
        } else {
            failed_ = true;
        }
        for (const auto &argument : expr->template_arguments()) {
            TraverseTemplateArgumentLoc(argument);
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
            loc.getAs<ParenTypeLoc>() || loc.getAs<DecltypeTypeLoc>()) {
            return RecursiveASTVisitor::TraverseTypeLoc(loc);
        }
        if (loc.getAs<BuiltinTypeLoc>() || loc.getAs<AutoTypeLoc>()) {
            return true;
        }

        // `Box{1}` leaves the arguments of the class template to deduction.
        if (const auto deduced = loc.getAs<DeducedTemplateSpecializationTypeLoc>()) {
            const TemplateDecl *templ = deduced.getTypePtr()->getTemplateName().getAsTemplateDecl();
            if (auto name = templ != nullptr ? print_name(*templ) : std::nullopt) {
                replace(loc.getSourceRange(), std::move(*name));
            } else {
                failed_ = true;
            }
            return true;
        }

        const QualType type = loc.getType();
        if (type->isDependentType()) {
            TraverseType(type);
        }
        if (loc.getAs<TemplateTypeParmTypeLoc>()) {
            return true;
        }
        if (const auto *tag = type->getAsTagDecl(); tag != nullptr && tag->getParentFunctionOrMethod() != nullptr) {
            return true;
        }
        if (auto text = print_type(type, needs_simple_type)) {
            replace(loc.getSourceRange(), std::move(*text));
        } else {
            failed_ = true;
        }
        return true;
    }

    bool VisitTemplateTypeParmType(TemplateTypeParmType *type) {
        check_template_parameter(type->getIdentifier());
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

    void replace(SourceRange range, std::string text) {
        const CharSourceRange written = file_range(range);
        if (written.isInvalid()) {
            failed_ = failed_ || !is_written_globally(range.getBegin(), text);
            return;
        }
        const std::size_t begin = sm_.getFileOffset(written.getBegin());
        const std::size_t end   = sm_.getFileOffset(written.getEnd());
        if (sm_.getFileID(written.getBegin()) != file_ || begin < text_begin_ || end > text_end_) {
            failed_ = true;
            return;
        }

        // A comma would split the argument of a macro.
        if (range.getBegin().isMacroID() && text.find(',') != std::string::npos) {
            const SourceLocation expansion = sm_.getExpansionLoc(range.getBegin());
            if (sm_.getFileID(expansion) == file_ && sm_.getFileOffset(expansion) >= text_begin_ && sm_.getFileOffset(expansion) < begin) {
                failed_ = true;
                return;
            }
        }
        replacements_.push_back({.offset = begin - text_begin_, .length = end - begin, .text = std::move(text)});
    }

    // A macro body can stay as it is when its first name is found from the
    // global namespace.
    [[nodiscard]] bool is_written_globally(SourceLocation begin, llvm::StringRef name) const {
        llvm::SmallString<32> buffer;
        const llvm::StringRef token = Lexer::getSpelling(sm_.getSpellingLoc(begin), buffer, sm_, lang_opts_);
        if (token == "::") {
            return true;
        }
        return name.consume_front("::") && name.take_while([](char c) { return isAsciiIdentifierContinue(c); }) == token;
    }

    [[nodiscard]] static SourceRange name_range(NestedNameSpecifierLoc qualifier, const DeclarationNameInfo &name) {
        return {qualifier ? qualifier.getBeginLoc() : name.getBeginLoc(), name.getEndLoc()};
    }

    void rewrite_name(const DeclRefExpr &expr) {
        const ValueDecl &decl = *expr.getDecl();
        if (llvm::isa<NonTypeTemplateParmDecl>(decl)) {
            check_template_parameter(decl.getIdentifier());
            return;
        }
        if (decl.getParentFunctionOrMethod() != nullptr) {
            return;
        }
        if (const auto *function = llvm::dyn_cast<FunctionDecl>(&decl); function != nullptr && function->isImplicit()) {
            return;
        }

        const SourceRange range = name_range(expr.getQualifierLoc(), expr.getNameInfo());
        if (auto name = print_name(decl)) {
            replace(range, std::move(*name));
            return;
        }
        auto value = &expr != address_operand_ && !expr.hasExplicitTemplateArgs() ? print_value(expr) : std::nullopt;
        if (value) {
            replace(range, std::move(*value));
        } else {
            failed_ = true;
        }
    }

    // An uninstantiated default argument still names the parameters of the
    // class template, which the mock does not have.
    void check_template_parameter(const IdentifierInfo *name) {
        if (!param_.hasUninstantiatedDefaultArg() || name == nullptr) {
            return;
        }
        const auto *function = llvm::dyn_cast<FunctionDecl>(param_.getDeclContext());
        const auto *templ    = function != nullptr ? function->getDescribedFunctionTemplate() : nullptr;
        failed_ = failed_ || templ == nullptr ||
                  std::ranges::none_of(*templ->getTemplateParameters(), [&](const NamedDecl *own) { return own->getIdentifier() == name; });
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

    // The mock reads the protected names of its base class, but never private ones.
    [[nodiscard]] bool is_accessible(const NamedDecl &decl) const {
        for (const Decl *current = &decl; current != nullptr;) {
            if (const auto *specialization = llvm::dyn_cast<ClassTemplateSpecializationDecl>(current)) {
                if (!std::ranges::all_of(specialization->getTemplateArgs().asArray(),
                                         [&](const TemplateArgument &argument) { return is_accessible(argument); })) {
                    return false;
                }
                current = specialization->getSpecializedTemplate();
            }
            const AccessSpecifier access = current->getAccess();
            if (access == AS_private || (access == AS_protected && !derives_from_target_)) {
                return false;
            }
            const DeclContext *context = current->getDeclContext();
            current                    = context != nullptr ? Decl::castFromDeclContext(context) : nullptr;
        }
        return true;
    }

    [[nodiscard]] bool is_accessible(const TemplateArgument &argument) const {
        if (argument.getKind() == TemplateArgument::Pack) {
            return std::ranges::all_of(argument.pack_elements(), [&](const TemplateArgument &element) { return is_accessible(element); });
        }
        return argument.getKind() != TemplateArgument::Type || is_accessible(argument.getAsType());
    }

    [[nodiscard]] bool is_accessible(QualType type) const {
        while (true) {
            if (const QualType pointee = type->getPointeeType(); !pointee.isNull()) {
                type = pointee;
            } else if (const auto *array = type->getAsArrayTypeUnsafe()) {
                type = array->getElementType();
            } else {
                break;
            }
        }
        if (const auto *function = type->getAs<FunctionProtoType>()) {
            return is_accessible(function->getReturnType()) &&
                   std::ranges::all_of(function->param_types(), [&](QualType parameter) { return is_accessible(parameter); });
        }
        const auto *tag = type->getAsTagDecl();
        return tag == nullptr || is_accessible(*tag);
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

        std::optional<std::string> literal;
        if (result.Val.isInt()) {
            const llvm::APSInt &value = result.Val.getInt();
            if (type == ctx_.IntTy && value.isNonNegative()) {
                return std::to_string(value.getZExtValue());
            }
            literal = print_integer(value);
        } else if (result.Val.isFloat()) {
            literal = print_floating(result.Val.getFloat(), type);
        }
        const auto name = print_type(type);
        if (!literal || !name) {
            return std::nullopt;
        }
        return fmt::format("static_cast<{}>({})", *name, *literal);
    }

    [[nodiscard]] static std::optional<std::string> print_integer(const llvm::APSInt &value) {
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

    // A hexadecimal literal is exact.
    [[nodiscard]] static std::optional<std::string> print_floating(const llvm::APFloat &value, QualType type) {
        const auto *builtin = type->getAs<BuiltinType>();
        if (!value.isFinite() || builtin == nullptr || builtin->getKind() == BuiltinType::Float128 ||
            builtin->getKind() == BuiltinType::Ibm128) {
            return std::nullopt;
        }
        char           digits[80]; // NOLINT(modernize-avoid-c-arrays): required by APFloat
        const unsigned length = value.convertToHexString(digits, 0, false, llvm::APFloat::rmNearestTiesToEven);
        return std::string(digits, length) + (builtin->getKind() == BuiltinType::LongDouble ? "L" : "");
    }

    [[nodiscard]] std::optional<std::string> print_literal_call(const UserDefinedLiteral &literal) const {
        const FunctionDecl *callee = literal.getDirectCallee();
        auto                name   = callee != nullptr ? print_name(*callee) : std::nullopt;
        if (!name) {
            return std::nullopt;
        }
        if (literal.getLiteralOperatorKind() == UserDefinedLiteral::LOK_Template) {
            const auto arguments = print_literal_template_arguments(literal, *callee);
            return arguments ? std::optional(*name + *arguments + "()") : std::nullopt;
        }

        // Clang keeps the literal without its suffix, and the length of a string.
        std::string              text = std::move(*name) + "(";
        llvm::raw_string_ostream out(text);
        for (unsigned i = 0; i < literal.getNumArgs(); ++i) {
            out << (i != 0 ? ", " : "");
            literal.getArg(i)->IgnoreImpCasts()->printPretty(out, nullptr, PrintingPolicy(lang_opts_));
        }
        out << ")";
        out.flush();
        return text;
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
    std::size_t                  text_begin_        = 0;
    std::size_t                  text_end_          = 0;
    const Expr                  *address_operand_   = nullptr;
    bool                         needs_simple_type_ = false;
    bool                         failed_            = false;
    std::vector<TextReplacement> replacements_;
};

} // namespace

std::optional<std::string> print_mock_default_argument(const ParmVarDecl &param, const ASTContext &ctx, bool derives_from_target) {
    // Clang does not instantiate the default arguments of a member template
    // together with its class template.
    const Expr *expr = param.hasUninstantiatedDefaultArg() ? param.getUninstantiatedDefaultArg() : param.getDefaultArg();
    return expr != nullptr ? DefaultArgumentPrinter(param, ctx, derives_from_target).print(*expr) : std::nullopt;
}

} // namespace gentest::codegen
