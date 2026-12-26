// Discovery using clang AST and attribute validation.
#pragma once

#include "model.hpp"
#include "validate.hpp"

#include <clang/ASTMatchers/ASTMatchFinder.h>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace gentest::codegen {

class AttributeTokens;

// AST matcher callback that classifies functions as tests based on parsed
// attributes and validation rules.
class TestCaseCollector : public clang::ast_matchers::MatchFinder::MatchCallback {
  public:
    // out: vector to append discovered tests to.
    // tokens: the recorded tokens of the translation unit being matched.
    explicit TestCaseCollector(std::vector<TestCaseInfo> &out, const AttributeTokens &tokens, bool strict_fixture, bool allow_includes,
                               bool header_declaration_registration = false, bool module_importer_registration = false);

    // Called by clang tooling; extracts a TestCaseInfo from a definition in
    // wrapper mode, or a header declaration in additive-registration mode.
    void                                run(const clang::ast_matchers::MatchFinder::MatchResult &result) override;
    std::optional<clang::TraversalKind> getCheckTraversalKind() const override { return clang::TK_IgnoreUnlessSpelledInSource; }

    // Whether any hard validation errors were observed.
    [[nodiscard]] bool has_errors() const;

  private:
    std::vector<TestCaseInfo> &out_;
    const AttributeTokens     &tokens_;
    bool                       strict_fixture_                  = false;
    bool                       allow_includes_                  = false;
    bool                       header_declaration_registration_ = false;
    bool                       module_importer_registration_    = false;
    // Keep distinct declarations even if they share a source line.
    std::set<std::tuple<std::string, std::string, std::string>> seen_;
    mutable bool                                                had_error_ = false;
    // Namespaces whose attributes this collector has already validated.
    std::unordered_set<const clang::NamespaceDecl *> validated_namespaces_;
    // Enforce unique final base names (suite_path/base), before decorations
    mutable std::unordered_map<std::string, std::string> unique_base_locations_;
};

// AST matcher callback that collects suite/global fixture declarations.
class FixtureDeclCollector : public clang::ast_matchers::MatchFinder::MatchCallback {
  public:
    explicit FixtureDeclCollector(std::vector<FixtureDeclInfo> &out, const AttributeTokens &tokens,
                                  bool header_declaration_registration = false, bool module_importer_registration = false);

    void                                run(const clang::ast_matchers::MatchFinder::MatchResult &result) override;
    std::optional<clang::TraversalKind> getCheckTraversalKind() const override { return clang::TK_IgnoreUnlessSpelledInSource; }

    [[nodiscard]] bool has_errors() const;

  private:
    void report(const clang::CXXRecordDecl &decl, const clang::SourceManager &sm, std::string_view message) const;

    std::vector<FixtureDeclInfo> &out_;
    const AttributeTokens        &tokens_;
    bool                          header_declaration_registration_ = false;
    bool                          module_importer_registration_    = false;
    mutable bool                  had_error_                       = false;
    // Namespaces whose attributes this collector has already validated.
    std::unordered_set<const clang::NamespaceDecl *> validated_namespaces_;
};

// Resolve free-function fixture uses against discovered fixture declarations.
// Returns false on validation error.
bool resolve_free_fixtures(std::vector<TestCaseInfo> &cases, std::vector<FixtureDeclInfo> &fixtures);
bool resolve_free_fixtures(std::vector<TestCaseInfo> &cases, const std::vector<FixtureDeclInfo> &fixtures);

} // namespace gentest::codegen
