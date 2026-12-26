// Platform/tooling support helpers for clang-tooling invocation.
#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/ASTMatchers/ASTMatchFinder.h>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/Support/FileSystem.h>
#include <set>
#include <span>
#include <string>

namespace gentest::codegen {

// The files passed to this run, by identity. An include directory or a
// precompiled header can mark one of them as a system header, but its cases
// still belong to the target.
class ListedInputs {
  public:
    ListedInputs() = default;
    explicit ListedInputs(std::span<const std::string> paths);

    [[nodiscard]] bool contains(const clang::SourceManager &source_manager, clang::SourceLocation location) const;

    // Whether declarations here belong to the compiler or a third party.
    [[nodiscard]] bool excludes(const clang::SourceManager &source_manager, clang::SourceLocation location) const;

  private:
    std::set<llvm::sys::fs::UniqueID> files_;
};

struct SourceTraversalPolicy {
    bool                allow_includes      = false;
    bool                allow_mock_includes = false;
    const ListedInputs *listed_inputs       = nullptr;

    [[nodiscard]] bool accepts(const clang::Decl &decl, const clang::SourceManager &source_manager) const;
};

// Matches declarations lexically owned by the source being scanned without
// recursively traversing declarations deserialized from imported AST files.
class SourceDeclMatcher final {
  public:
    SourceDeclMatcher(clang::ast_matchers::MatchFinder &finder, clang::ASTContext &context, SourceTraversalPolicy policy);

    void match(clang::Decl *decl);

  private:
    clang::ast_matchers::MatchFinder          &finder_;
    clang::ASTContext                         &context_;
    SourceTraversalPolicy                      policy_;
    llvm::SmallPtrSet<const clang::Decl *, 32> visited_;
};

} // namespace gentest::codegen
