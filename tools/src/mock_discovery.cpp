#include "mock_discovery.hpp"

#include "log.hpp"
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
#include <clang/Sema/Sema.h>
#include <filesystem>
#include <fmt/format.h>
#include <fstream>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/ADT/StringRef.h>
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

[[nodiscard]] std::size_t find_top_level_default_argument(std::string_view text) {
    int angles = 0;
    int parens = 0;
    int braces = 0;
    int square = 0;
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
        case '=':
            if (angles == 0 && parens == 0 && braces == 0 && square == 0) {
                return i;
            }
            break;
        default: break;
        }
    }
    return std::string_view::npos;
}

[[nodiscard]] std::string insert_template_parameter_name(std::string text, std::string_view fallback_name) {
    if (fallback_name.empty()) {
        return text;
    }
    if (text.empty()) {
        return std::string(fallback_name);
    }
    const auto eq_pos = find_top_level_default_argument(text);
    if (eq_pos == std::string_view::npos) {
        text.push_back(' ');
        text += fallback_name;
        return text;
    }
    std::string out;
    out.reserve(text.size() + fallback_name.size() + 1);
    out.append(llvm::StringRef(text).substr(0, eq_pos).rtrim().str());
    out.push_back(' ');
    out.append(fallback_name);
    out.push_back(' ');
    out.append(llvm::StringRef(text).substr(eq_pos).ltrim().str());
    return out;
}

[[nodiscard]] std::string print_template_argument_semantic(const TemplateArgumentLoc &arg_loc, const PrintingPolicy &policy) {
    if (arg_loc.getArgument().isNull()) {
        return {};
    }
    std::string              text;
    llvm::raw_string_ostream os(text);
    arg_loc.getArgument().print(policy, os, true);
    os.flush();
    return llvm::StringRef(text).trim().str();
}

[[nodiscard]] std::string strip_template_parameter_default(std::string text) {
    const auto eq_pos = find_top_level_default_argument(text);
    if (eq_pos == std::string_view::npos) {
        return text;
    }
    return llvm::StringRef(text).substr(0, eq_pos).rtrim().str();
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
    auto policy = PrintingPolicy(ctx.getLangOpts());
    policy.adjustForCPlusPlus();
    policy.SuppressScope          = false;
    policy.FullyQualifiedName     = true;
    policy.SuppressUnwrittenScope = false;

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
        const std::string default_text = print_template_argument_semantic(param.getDefaultArgument(), policy);
        if (!default_text.empty()) {
            text += " = ";
            text += default_text;
        }
    }
    return text;
}

[[nodiscard]] std::string print_template_parameter_decl(const NamedDecl &param, std::string_view fallback_name, const ASTContext &ctx) {
    auto policy = PrintingPolicy(ctx.getLangOpts());
    policy.adjustForCPlusPlus();
    policy.SuppressScope          = false;
    policy.FullyQualifiedName     = true;
    policy.SuppressUnwrittenScope = false;

    if (const auto *ttp = llvm::dyn_cast<TemplateTemplateParmDecl>(&param)) {
        return print_template_template_parameter_decl(*ttp, fallback_name, ctx);
    }

    std::string text;
    if (const auto *nttp = llvm::dyn_cast<NonTypeTemplateParmDecl>(&param)) {
        // Print the parameter type with the shared printer so namespace-scope
        // names are globally qualified, placing the name inside the declarator.
        std::string declarator = param.getNameAsString().empty() ? std::string(fallback_name) : param.getNameAsString();
        if (nttp->isParameterPack() && !nttp->getType()->getAs<PackExpansionType>()) {
            declarator.insert(0, "...");
        }
        text = print_mock_type(nttp->getType(), ctx, MockTypeSpelling::AsWritten, declarator);
    } else {
        llvm::raw_string_ostream os(text);
        param.print(os, policy);
        os.flush();

        text = strip_template_parameter_default(llvm::StringRef(text).trim().str());
        if (param.getNameAsString().empty() && !fallback_name.empty()) {
            text = insert_template_parameter_name(std::move(text), fallback_name);
        }
    }

    std::string default_text;
    if (const auto *ttp = llvm::dyn_cast<TemplateTypeParmDecl>(&param)) {
        if (ttp->hasDefaultArgument()) {
            const TemplateArgument &default_arg = ttp->getDefaultArgument().getArgument();
            default_text                        = default_arg.getKind() == TemplateArgument::Type
                                                      ? print_type_as_written(default_arg.getAsType(), ctx)
                                                      : print_template_argument_semantic(ttp->getDefaultArgument(), policy);
        }
    } else if (const auto *nttp = llvm::dyn_cast<NonTypeTemplateParmDecl>(&param)) {
        if (nttp->hasDefaultArgument()) {
            default_text = print_template_argument_semantic(nttp->getDefaultArgument(), policy);
        }
    }
    if (!default_text.empty()) {
        text += " = ";
        text += default_text;
    }
    return text;
}

[[nodiscard]] TemplateParamInfo build_template_param_info(const NamedDecl &param, std::string fallback_name = {}) {
    TemplateParamInfo info{};
    info.name = param.getNameAsString();
    if (info.name.empty()) {
        info.name = std::move(fallback_name);
    }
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

struct DefaultArgumentReplacement {
    std::size_t offset = 0;
    std::size_t length = 0;
    std::string text;
};

struct DefaultArgumentTextRange {
    std::size_t begin_offset = 0;
    std::size_t text_size    = 0;
};

[[nodiscard]] bool should_qualify_default_arg_decl(const NamedDecl &decl) {
    const DeclContext *context = decl.getDeclContext();
    return llvm::isa_and_nonnull<TranslationUnitDecl>(context) || llvm::isa_and_nonnull<NamespaceDecl>(context) ||
           llvm::isa_and_nonnull<CXXRecordDecl>(context) || llvm::isa_and_nonnull<EnumDecl>(context);
}

[[nodiscard]] std::string qualified_default_arg_decl_name(const NamedDecl &decl) {
    if (!should_qualify_default_arg_decl(decl)) {
        return {};
    }
    std::string qualified = decl.getQualifiedNameAsString();
    if (qualified.empty()) {
        return {};
    }
    if (!qualified.starts_with("::")) {
        qualified.insert(0, "::");
    }
    return qualified;
}

class DefaultArgumentDeclRefQualifier : public RecursiveASTVisitor<DefaultArgumentDeclRefQualifier> {
  public:
    DefaultArgumentDeclRefQualifier(const ASTContext &ctx, const SourceManager &sm, const LangOptions &lang_opts, FileID file_id,
                                    DefaultArgumentTextRange range)
        : ctx_(ctx), sm_(sm), lang_opts_(lang_opts), file_id_(file_id), begin_offset_(range.begin_offset), text_size_(range.text_size) {}

    // RecursiveASTVisitor dispatch requires these exact callback names.
    // NOLINTBEGIN(bugprone-derived-method-shadowing-base-method)
    bool VisitStmt(Stmt *stmt) {
        // Re-expanding even a nested macro can change name lookup or __LINE__.
        return !stmt->getBeginLoc().isMacroID() && !stmt->getEndLoc().isMacroID();
    }

    // A cast such as (Byte)256 can resolve Byte in a different class.
    bool VisitCStyleCastExpr(CStyleCastExpr *) { return false; }

    bool VisitDeclRefExpr(DeclRefExpr *expr) {
        if (expr == nullptr) {
            return true;
        }
        const auto *decl = expr->getDecl();
        if (decl == nullptr) {
            return true;
        }
        const std::string replacement = qualified_default_arg_decl_name(*decl);
        if (replacement.empty()) {
            return true;
        }

        if (decl->getAccess() == AS_private || expr->hasExplicitTemplateArgs()) {
            return false;
        }
        if (expr->hasQualifier()) {
            add_range_replacement(expr->getSourceRange(), replacement);
        } else {
            add_token_replacement(expr->getLocation(), replacement);
        }
        return true;
    }

    bool VisitCXXFunctionalCastExpr(CXXFunctionalCastExpr *expr) {
        if (expr == nullptr) {
            return true;
        }
        add_type_replacement(expr->getTypeInfoAsWritten());
        return true;
    }

    bool VisitCXXTemporaryObjectExpr(CXXTemporaryObjectExpr *expr) {
        if (expr == nullptr) {
            return true;
        }
        add_type_replacement(expr->getTypeSourceInfo());
        return true;
    }

    bool VisitCXXNamedCastExpr(CXXNamedCastExpr *expr) {
        if (expr == nullptr) {
            return true;
        }
        add_type_replacement(expr->getTypeInfoAsWritten());
        return true;
    }

    bool VisitUnaryExprOrTypeTraitExpr(UnaryExprOrTypeTraitExpr *expr) {
        if (expr == nullptr || !expr->isArgumentType()) {
            return true;
        }
        add_type_replacement(expr->getArgumentTypeInfo());
        return true;
    }
    // NOLINTEND(bugprone-derived-method-shadowing-base-method)

    [[nodiscard]] const std::vector<DefaultArgumentReplacement> &replacements() const { return replacements_; }

  private:
    void add_token_replacement(SourceLocation loc, std::string replacement) {
        loc = sm_.getFileLoc(loc);
        if (loc.isInvalid() || sm_.getFileID(loc) != file_id_) {
            return;
        }
        const std::size_t absolute_offset = sm_.getFileOffset(loc);
        if (absolute_offset < begin_offset_) {
            return;
        }
        const std::size_t offset = absolute_offset - begin_offset_;
        const unsigned    length = Lexer::MeasureTokenLength(loc, sm_, lang_opts_);
        if (length == 0 || offset + length > text_size_) {
            return;
        }

        replacements_.push_back(DefaultArgumentReplacement{.offset = offset, .length = length, .text = std::move(replacement)});
    }

    void add_range_replacement(SourceRange range, std::string replacement) {
        SourceLocation begin = sm_.getFileLoc(range.getBegin());
        SourceLocation end   = sm_.getFileLoc(range.getEnd());
        if (begin.isInvalid() || end.isInvalid() || sm_.getFileID(begin) != file_id_ || sm_.getFileID(end) != file_id_) {
            return;
        }
        const SourceLocation after_end = Lexer::getLocForEndOfToken(end, 0, sm_, lang_opts_);
        if (after_end.isInvalid() || sm_.getFileID(after_end) != file_id_) {
            return;
        }
        const std::size_t absolute_begin = sm_.getFileOffset(begin);
        const std::size_t absolute_end   = sm_.getFileOffset(after_end);
        if (absolute_begin < begin_offset_ || absolute_end < absolute_begin) {
            return;
        }
        const std::size_t offset = absolute_begin - begin_offset_;
        const std::size_t length = absolute_end - absolute_begin;
        if (length == 0 || offset + length > text_size_) {
            return;
        }
        replacements_.push_back(DefaultArgumentReplacement{.offset = offset, .length = length, .text = std::move(replacement)});
    }

    void add_type_replacement(const TypeSourceInfo *type_info) {
        if (type_info == nullptr) {
            return;
        }
        const QualType type = type_info->getType();
        if (type.isNull() || type->isDependentType() ||
            (!type->isRecordType() && !type->isEnumeralType() && !type->isArrayType() && !llvm::isa<TypedefType>(type.getTypePtr()))) {
            return;
        }

        std::string replacement = print_type(type, ctx_);
        if (replacement.empty()) {
            return;
        }
        add_range_replacement(type_info->getTypeLoc().getSourceRange(), std::move(replacement));
    }

    const ASTContext                       &ctx_;
    const SourceManager                    &sm_;
    const LangOptions                      &lang_opts_;
    FileID                                  file_id_;
    std::size_t                             begin_offset_;
    std::size_t                             text_size_;
    std::vector<DefaultArgumentReplacement> replacements_;
};

void apply_default_argument_replacements(std::string &text, std::vector<DefaultArgumentReplacement> replacements) {
    // A qualified type already includes nested expressions such as array bounds.
    std::ranges::sort(replacements, [](const auto &lhs, const auto &rhs) {
        return lhs.offset == rhs.offset ? lhs.length > rhs.length : lhs.offset < rhs.offset;
    });

    std::string result;
    std::size_t next = 0;
    for (const auto &replacement : replacements) {
        if (replacement.offset < next) {
            if (replacement.offset + replacement.length > next) {
                text.clear();
                return;
            }
            continue;
        }
        result.append(text, next, replacement.offset - next);
        result += replacement.text;
        next = replacement.offset + replacement.length;
    }
    result.append(text, next);
    text = std::move(result);
}

[[nodiscard]] std::string print_default_argument(const ParmVarDecl &param, const ASTContext &ctx) {
    if (!param.hasDefaultArg() || param.hasUnparsedDefaultArg()) {
        return {};
    }

    const Expr *expr = param.hasUninstantiatedDefaultArg() ? param.getUninstantiatedDefaultArg() : param.getDefaultArg();
    if (expr == nullptr || (param.hasUninstantiatedDefaultArg() && expr->isInstantiationDependent())) {
        return {};
    }
    const SourceRange range = expr->getSourceRange();
    if (range.isInvalid() || range.getBegin().isMacroID() || range.getEnd().isMacroID()) {
        return {};
    }

    const SourceManager &sm        = ctx.getSourceManager();
    const LangOptions   &lang_opts = ctx.getLangOpts();
    const SourceLocation begin     = sm.getFileLoc(range.getBegin());
    const SourceLocation end       = sm.getFileLoc(range.getEnd());
    const auto           raw_text  = Lexer::getSourceText(CharSourceRange::getTokenRange(begin, end), sm, lang_opts);
    std::string          text      = raw_text.str();
    if (text.empty()) {
        return {};
    }

    // A macro can be buried in a type or operator without appearing at
    // either end of any statement. Check the original tokens, even after #undef.
    Lexer lexer(begin, lang_opts, text.data(), text.data(), text.data() + text.size());
    Token token;
    do {
        lexer.LexFromRawLexer(token);
        if (token.is(tok::raw_identifier) &&
            (token.needsCleaning() || token.hasUCN() || ctx.Idents.get(token.getRawIdentifier()).hadMacroDefinition())) {
            return {};
        }
    } while (token.isNot(tok::eof));

    {
        const FileID                    file_id = sm.getFileID(begin);
        DefaultArgumentDeclRefQualifier qualifier(
            ctx, sm, lang_opts, file_id, DefaultArgumentTextRange{.begin_offset = sm.getFileOffset(begin), .text_size = text.size()});
        if (!qualifier.TraverseStmt(const_cast<Expr *>(expr))) {
            return {};
        }
        apply_default_argument_replacements(text, qualifier.replacements());
    }

    return llvm::StringRef(text).trim().str();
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
    info.default_arg        = print_default_argument(param, ctx);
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
};

[[nodiscard]] CallableTemplateInfo capture_callable_template_info(const FunctionDecl &function, const ASTContext &ctx) {
    CallableTemplateInfo info;
    const auto          *templ = function.getDescribedFunctionTemplate();
    if (templ == nullptr) {
        return info;
    }

    std::size_t template_index = 0;
    for (const auto *param : *templ->getTemplateParameters()) {
        info.params.push_back(build_template_param_info(*param, fmt::format("gentest_tparam_{}_", template_index++)));
    }
    info.prefix = print_template_parameter_list(*templ->getTemplateParameters(), info.params, ctx);
    return info;
}

[[nodiscard]] std::vector<MockParamInfo> capture_callable_parameters(const FunctionDecl &function, const ASTContext &ctx) {
    std::vector<MockParamInfo> parameters;
    parameters.reserve(function.getNumParams());

    const bool is_template = function.getDescribedFunctionTemplate() != nullptr;
    auto       names       = parameter_names(function);
    for (const auto *param : function.parameters()) {
        parameters.push_back(build_param_info(*param, ctx, is_template, std::move(names[parameters.size()])));
        if (param->hasDefaultArg() && parameters.back().default_arg.empty()) {
            // Defaults must form a trailing sequence. Keep any later safe ones.
            for (auto &prior : parameters) {
                prior.default_arg.clear();
            }
            log_err("gentest_codegen: {}: warning: omitting default arguments through parameter {} of {} because the expression "
                    "cannot be reproduced safely\n",
                    param->getLocation().printToString(ctx.getSourceManager()), parameters.size(), function.getQualifiedNameAsString());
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
    key += method.return_type;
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
    if (!function.getTrailingRequiresClause() || function.getDescribedFunctionTemplate() != nullptr || sema == nullptr) {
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

[[nodiscard]] bool is_publicly_nameable(const TagDecl &tag);

[[nodiscard]] bool is_publicly_nameable(QualType type) {
    while (!type->getPointeeType().isNull()) {
        type = type->getPointeeType();
    }
    const auto *tag = type->getAsTagDecl();
    return tag == nullptr || is_publicly_nameable(*tag);
}

[[nodiscard]] bool is_publicly_nameable(const TemplateArgument &argument) {
    if (argument.getKind() == TemplateArgument::Pack) {
        return std::ranges::all_of(argument.pack_elements(), [](const TemplateArgument &element) { return is_publicly_nameable(element); });
    }
    return argument.getKind() != TemplateArgument::Type || is_publicly_nameable(argument.getAsType());
}

// True when generated code outside every class can write the name of `tag`.
[[nodiscard]] bool is_publicly_nameable(const TagDecl &tag) {
    const NamedDecl *decl = &tag;
    while (decl != nullptr) {
        if (const auto *specialization = llvm::dyn_cast<ClassTemplateSpecializationDecl>(decl)) {
            if (!std::ranges::all_of(specialization->getTemplateArgs().asArray(),
                                     [](const TemplateArgument &argument) { return is_publicly_nameable(argument); })) {
                return false;
            }
            decl = specialization->getSpecializedTemplate();
        }
        if (decl->getAccess() == AS_private || decl->getAccess() == AS_protected) {
            return false;
        }
        decl = llvm::dyn_cast<CXXRecordDecl>(decl->getDeclContext());
    }
    return true;
}

[[nodiscard]] std::string unsupported_native_mock_method_reason(const CXXMethodDecl &method) {
    if (method.isPureVirtual() && (method.isCopyAssignmentOperator() || method.isMoveAssignmentOperator())) {
        return fmt::format("gentest::mock does not support pure virtual assignment operators: {}", method.getQualifiedNameAsString());
    }
    if (llvm::isa<CXXConversionDecl>(method)) {
        return fmt::format("gentest::mock does not support conversion operators: {}", method.getQualifiedNameAsString());
    }
    if (const auto *templ = method.getDescribedFunctionTemplate()) {
        if (templ->isAbbreviated() || templ->hasAssociatedConstraints()) {
            return fmt::format("gentest::mock does not support constrained or abbreviated member templates: {}",
                               method.getQualifiedNameAsString());
        }
        const auto result = method.getReturnType();
        if (result->getContainedAutoType() || (result->isDependentType() && result->getAs<DecltypeType>())) {
            return fmt::format("gentest::mock does not support deduced or decltype member template returns: {}",
                               method.getQualifiedNameAsString());
        }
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
    info.all_members_mocked         = definition_record->getNumBases() == 0;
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
    // constructibility.
    llvm::SmallPtrSet<const Decl *, 16> captured_ctors;
    auto                                capture_ctor = [&](const CXXConstructorDecl *ctor) {
        if (ctor == nullptr)
            return;
        if (!captured_ctors.insert(ctor->getCanonicalDecl()).second)
            return;
        if (ctor->getNumParams() == 0)
            return;
        if (ctor->isCopyConstructor() || ctor->isMoveConstructor())
            return;
        if (ctor->isDeleted() || ctor->isInheritingConstructor())
            return;
        if (!is_supported_access(ctor->getAccess()) || !satisfies_constraints(*ctor, sema_))
            return;

        // The compiler can inherit public passkey constructors without naming
        // their private parameter types in the mock's declaration.
        if (info.derive_for_virtual && ctor->getAccess() == AS_public &&
            std::ranges::any_of(ctor->parameters(), [](const auto *param) { return !is_publicly_nameable(param->getType()); })) {
            info.inherits_constructors = true;
            return;
        }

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
        auto template_info        = capture_callable_template_info(*ctor, ctx);
        ctor_info.template_prefix = std::move(template_info.prefix);
        ctor_info.template_params = std::move(template_info.params);
        ctor_info.parameters      = capture_callable_parameters(*ctor, ctx);

        info.constructors.push_back(std::move(ctor_info));
    };

    for (const auto *ctor : definition_record->ctors()) {
        capture_ctor(ctor);
    }
    for (const auto *decl : definition_record->decls()) {
        // Leave inherited constructors to normal C++ overload resolution.
        // Discovering an unused one must not instantiate its body.
        if (const auto *shadow = llvm::dyn_cast<ConstructorUsingShadowDecl>(decl); shadow && info.derive_for_virtual) {
            const auto *candidate = shadow->getTargetDecl();
            if (const auto *templ = llvm::dyn_cast<FunctionTemplateDecl>(candidate)) {
                candidate = templ->getTemplatedDecl();
            }
            if (const auto *ctor = llvm::dyn_cast<CXXConstructorDecl>(candidate);
                ctor && ctor->getAccess() == AS_public && !ctor->isDeleted() && !ctor->isCopyOrMoveConstructor()) {
                info.inherits_constructors = true;
            }
        }
        const auto *ft = llvm::dyn_cast<FunctionTemplateDecl>(decl);
        if (ft == nullptr)
            continue;
        capture_ctor(llvm::dyn_cast<CXXConstructorDecl>(ft->getTemplatedDecl()));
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

    llvm::SmallPtrSet<const CXXMethodDecl *, 32> captured_method_decls;
    std::vector<std::string>                     captured_method_signatures;
    std::vector<std::string>                     unhidden_method_names;
    std::vector<std::string>                     inaccessible_method_names;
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
        if (!is_supported_access(method->getAccess())) {
            if (!method->isStatic() && !method->isDeleted()) {
                info.all_members_mocked = false;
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
            info.all_members_mocked = false;
            if (method->isPureVirtual()) {
                had_error_ = true;
                const std::string message =
                    fmt::format("gentest::mock cannot mock final pure virtual methods: {}", method->getQualifiedNameAsString());
                report(*result.SourceManager, use_loc, message);
            }
            unhidden_method_names.push_back(method->getNameAsString());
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
        const bool is_template             = method->getDescribedFunctionTemplate() != nullptr;
        method_info.return_type            = print_return_type(method->getReturnType(), ctx, is_template);
        method_info.is_protected           = method->getAccess() == AS_protected;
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
        method_info.parameters             = capture_callable_parameters(*method, ctx);

        // Name a virtual overload through its declaring class, even if a derived
        // overload hides it. Module consumers may see only the target's name.
        if (method->isVirtual() && !method_info.is_protected && !from_named_module && is_publicly_nameable(*method->getParent())) {
            auto add_owner = [&](const CXXMethodDecl &decl) {
                method_info.declaring_classes.push_back(print_type(decl.getThisType()->getPointeeType().getUnqualifiedType(), ctx));
            };
            add_owner(*method);
            for (const auto *base : method->overridden_methods()) {
                if (base->getAccess() == AS_public && is_publicly_nameable(*base->getParent()) &&
                    ctx.hasSameType(method->getReturnType(), base->getReturnType())) {
                    add_owner(*base);
                }
            }
        }

        const std::string signature = method_signature_key(method_info);
        const auto        existing  = std::ranges::find(captured_method_signatures, signature);
        if (existing != captured_method_signatures.end()) {
            // One override covers both bases and must honor the stricter exception specification.
            auto &merged = info.methods[static_cast<std::size_t>(existing - captured_method_signatures.begin())];
            if (method_info.qualifiers.is_noexcept && !merged.qualifiers.is_noexcept) {
                std::swap(merged, method_info);
            }
            if (!merged.declaring_classes.empty()) {
                merged.declaring_classes.insert(merged.declaring_classes.end(), method_info.declaring_classes.begin(),
                                                method_info.declaring_classes.end());
            }
            return;
        }
        captured_method_signatures.push_back(signature);
        info.methods.push_back(std::move(method_info));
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

    std::vector<std::string> captured_method_names;
    captured_method_names.reserve(info.methods.size());
    for (const auto &method : info.methods) {
        captured_method_names.push_back(method.method_name);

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
