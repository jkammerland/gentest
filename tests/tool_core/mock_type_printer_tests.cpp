#include "mock_type_printer.hpp"

#include <clang/AST/Decl.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Tooling.h>
#include <iostream>
#include <string>
#include <vector>

namespace {

// The compiler declares va_list as a class, an array of one or a plain
// pointer, depending on the target.
int check_va_list(const std::string &target, const std::vector<std::string> &expected) {
    const auto                 ast      = clang::tooling::buildASTFromCodeWithArgs(R"cpp(
        using va_list = __builtin_va_list;
        template <class T> struct Box {};
        void format(va_list value, const va_list value, va_list &value, const va_list &value, va_list *value, void (*value)(va_list),
                    Box<va_list> value);
    )cpp",
                                                                                   {"-std=c++20", "--target=" + target, "-Wno-everything"});
    const clang::FunctionDecl *function = nullptr;
    for (const auto *decl : ast->getASTContext().getTranslationUnitDecl()->decls()) {
        if (const auto *candidate = llvm::dyn_cast<clang::FunctionDecl>(decl); candidate && candidate->getName() == "format") {
            function = candidate;
        }
    }
    if (function == nullptr || function->getNumParams() != expected.size()) {
        std::cerr << "FAIL: missing va_list parameters for " << target << "\n";
        return 1;
    }

    int failures = 0;
    for (unsigned i = 0; i < function->getNumParams(); ++i) {
        const auto type = function->getParamDecl(i)->getType();
        const auto text =
            gentest::codegen::print_mock_type(type, ast->getASTContext(), gentest::codegen::MockTypeSpelling::Canonical, "value");
        if (text != expected[i]) {
            std::cerr << "FAIL: " << target << " va_list parameter " << i << ": " << text << '\n';
            ++failures;
        }
    }
    return failures;
}

} // namespace

int main() {
    // Keep the input independent of system headers and valid for every host ABI.
    const auto ast = clang::tooling::buildASTFromCodeWithArgs(R"cpp(
        namespace detail { struct Handle { int id; }; }
        template <class T> struct Box {};
        void pointers(int detail::Handle::*, int detail::Handle::* const,
                      int (detail::Handle::*)(double) const,
                      Box<int detail::Handle::*>);
    )cpp",
                                                              {"-std=c++20"});
    if (!ast || ast->getDiagnostics().hasErrorOccurred()) {
        std::cerr << "FAIL: cannot parse member pointer fixture\n";
        return 1;
    }

    const clang::FunctionDecl *function = nullptr;
    for (const auto *decl : ast->getASTContext().getTranslationUnitDecl()->decls()) {
        if (const auto *candidate = llvm::dyn_cast<clang::FunctionDecl>(decl); candidate && candidate->getName() == "pointers") {
            function = candidate;
        }
    }
    if (!function || function->getNumParams() != 4) {
        std::cerr << "FAIL: missing member pointer parameters\n";
        return 1;
    }

    // Exact spellings guard MSVC's parsing ambiguity; named and abstract
    // declarators must both retain qualification and member/function qualifiers.
    const std::string expected[] = {"int (::detail::Handle::*)", "int (::detail::Handle::*const)",
                                    "int (::detail::Handle::*)(double) const", "::Box<int (::detail::Handle::*)>"};
    const std::string named[]    = {"int (::detail::Handle::*value)", "int (::detail::Handle::*const value)",
                                    "int (::detail::Handle::*value)(double) const", "::Box<int (::detail::Handle::*)> value"};
    int               failures   = 0;
    for (unsigned i = 0; i < function->getNumParams(); ++i) {
        for (const auto spelling : {gentest::codegen::MockTypeSpelling::Canonical, gentest::codegen::MockTypeSpelling::AsWritten}) {
            const auto type       = function->getParamDecl(i)->getType();
            const auto abstract   = gentest::codegen::print_mock_type(type, ast->getASTContext(), spelling);
            const auto declarator = gentest::codegen::print_mock_type(type, ast->getASTContext(), spelling, "value");
            if (abstract != expected[i] || declarator != named[i]) {
                std::cerr << "FAIL: parameter " << i << ": " << abstract << " / " << declarator << '\n';
                ++failures;
            }
        }
    }

    failures +=
        check_va_list("x86_64-unknown-linux-gnu", {"::std::decay_t<::std::va_list> value", "::std::decay_t<const ::std::va_list> value",
                                                   "::std::va_list (&value)", "const ::std::va_list (&value)", "::std::va_list (*value)",
                                                   "void (*value)(::std::decay_t<::std::va_list>)", "::Box<::std::va_list> value"});
    failures += check_va_list("aarch64-unknown-linux-gnu",
                              {"::std::va_list value", "const ::std::va_list value", "::std::va_list &value", "const ::std::va_list &value",
                               "::std::va_list *value", "void (*value)(::std::va_list)", "::Box<::std::va_list> value"});
    failures += check_va_list("arm64-apple-macosx14", {"char *value", "char *const value", "char *&value", "char *const &value",
                                                       "char **value", "void (*value)(char *)", "::Box<char *> value"});
    return failures == 0 ? 0 : 1;
}
