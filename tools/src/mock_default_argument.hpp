#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <optional>
#include <string>

namespace clang {
class Sema;
}

namespace gentest::codegen {

// Prints the default argument of `param` for code that is emitted inside
// `namespace gentest`.
//
// The written text is kept, but names and types are replaced by their global
// spelling and user-defined literals by calls. A private name is replaced by
// its value, because the mock cannot access it. `derives_from_target` tells
// whether the mock can access protected names.
//
// `sema` instantiates the default arguments of class template members.
//
// Returns nothing when the mock cannot repeat the default argument.
[[nodiscard]] std::optional<std::string> print_mock_default_argument(const clang::ParmVarDecl &param, const clang::ASTContext &ctx,
                                                                     bool derives_from_target, clang::Sema *sema);

} // namespace gentest::codegen
