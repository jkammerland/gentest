// Parsing helpers for gentest attributes discovered by clang AST.
#pragma once

#include "model.hpp"
#include "parse_core.hpp"
#include "tooling_support.hpp"

#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Token.h>
#include <cstddef>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace clang {
class IdentifierInfo;
class Preprocessor;
} // namespace clang

namespace gentest::codegen {

// The tokens one translation unit hands to the parser. Clang drops attributes
// it does not know, so gentest reads them from here. Macros are expanded and
// directives and comments are gone: whatever text produced an attribute list,
// it directly precedes the declaration it belongs to.
class AttributeTokens {
  public:
    // Generated code includes the files that contain cases. With imported set, it
    // imports a module instead, which exports no macros.
    explicit AttributeTokens(const ListedInputs &listed_inputs, bool imported = false)
        : listed_inputs_(listed_inputs), imported_(imported) {}

    // Record the next translation unit, replacing the previous one. Attach
    // before the preprocessor enters its main file, and keep the preprocessor
    // alive while attributes are read.
    void attach(clang::Preprocessor &preprocessor);

    [[nodiscard]] const ListedInputs              &listed_inputs() const { return listed_inputs_; }
    [[nodiscard]] bool                             imported() const { return imported_; }
    [[nodiscard]] const std::vector<clang::Token> &tokens() const { return tokens_; }
    [[nodiscard]] clang::Preprocessor             &preprocessor() const { return *preprocessor_; }

    // The macros whose name was formed by ##, by the place in a file they expand to.
    using PastedMacros = std::multimap<clang::SourceLocation, clang::IdentifierInfo *>;
    [[nodiscard]] const PastedMacros &pasted_macros() const { return pasted_macros_; }

    // Position of the token at exactly this location.
    [[nodiscard]] std::optional<std::size_t> find(clang::SourceLocation location) const;

  private:
    class FileFilter;

    const ListedInputs       &listed_inputs_;
    const bool                imported_;
    clang::Preprocessor      *preprocessor_ = nullptr;
    std::vector<clang::Token> tokens_;
    PastedMacros              pasted_macros_;
    bool                      recording_ = true;
    // Token positions sorted by location, built by the first lookup.
    mutable std::vector<std::pair<clang::SourceLocation::UIntTy, std::size_t>> by_location_;
};

// collect_gentest_attributes_for (FunctionDecl): reads the attribute lists
// before the function declaration. Returns AttributeCollection with parsed
// `gentest::` attributes and a list of other namespaces encountered for
// informational diagnostics.
auto collect_gentest_attributes_for(const clang::FunctionDecl &func, const AttributeTokens &tokens) -> AttributeCollection;

// collect_gentest_attributes_for (CXXRecordDecl): reads the attribute lists
// between the class-key and the name of any declaration of a class/struct.
// Used to detect fixture-level flags such as `fixture(...)`.
auto collect_gentest_attributes_for(const clang::CXXRecordDecl &rec, const AttributeTokens &tokens) -> AttributeCollection;

auto collect_gentest_attributes_for(const clang::NamespaceDecl &ns, const AttributeTokens &tokens) -> AttributeCollection;

} // namespace gentest::codegen
