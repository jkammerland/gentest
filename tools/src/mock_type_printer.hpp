#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Type.h>
#include <clang/Basic/Module.h>
#include <llvm/ADT/APFloat.h>
#include <llvm/ADT/APSInt.h>
#include <optional>
#include <string>
#include <string_view>

namespace gentest::codegen {

// Spelling used for a type in a generated mock signature.
enum class MockTypeSpelling {
    // Print the canonical type. Used for ordinary (non-template) members.
    Canonical,
    // Keep the written sugar (template parameter names, alias templates,
    // typedefs), except for aliases that are not public. Used for member
    // function templates, whose signatures mention template parameters that
    // have no canonical spelling.
    AsWritten,
};

// Prints `type` for code that is emitted inside `namespace gentest`.
//
// Every name that is found by namespace-scope lookup (classes, enums,
// typedefs, templates, and declarations used as template arguments) is
// spelled with a leading `::`, including names nested in template arguments,
// function parameter lists, pointers, references and arrays. Template
// parameters keep their unqualified written names. Constructs that cannot be
// re-qualified from the AST alone (for example dependent names and
// value-dependent expressions) fall back to Clang's printer.
//
// A non-empty `declarator` (for example a parameter name) is placed where the
// C++ declarator syntax requires it: `void (*callback)(int)`, `int (&values)[2]`.
[[nodiscard]] std::string print_mock_type(clang::QualType type, const clang::ASTContext &ctx, MockTypeSpelling spelling,
                                          std::string_view declarator = {});

// Prints the name of `decl` with a leading `::`. Returns nothing for
// declarations that have no name outside their scope, such as local variables.
[[nodiscard]] std::optional<std::string> print_mock_declaration_name(const clang::NamedDecl &decl, const clang::ASTContext &ctx);

// Prints a default template argument as print_mock_type() prints the arguments
// of a type.
[[nodiscard]] std::string print_mock_template_argument(const clang::TemplateArgument &argument, const clang::ASTContext &ctx);

// Prints the `::ns::Concept<Args>` of `template <Concept<Args> T>`.
[[nodiscard]] std::string print_mock_type_constraint(const clang::TypeConstraint &constraint, const clang::ASTContext &ctx);

// Name for the unnamed template parameter at `index`, which includes the
// parameters that `auto` introduces in a parameter list.
[[nodiscard]] std::string mock_template_parameter_name(unsigned index);

// True when print_mock_type() writes only names that the generated mock may
// access, and only template arguments that it can spell. A mock that derives
// from its target also has access to protected names. `module_unit` is the unit
// that receives the mock. When it is set, the names have to be visible there.
[[nodiscard]] bool can_print_mock_type(clang::QualType type, const clang::ASTContext &ctx, MockTypeSpelling spelling,
                                       bool derives_from_target, const clang::Module *module_unit = nullptr);

// True when the generated mock may access `decl` and every scope it is in, and
// `module_unit` can see it.
[[nodiscard]] bool can_name_in_mock(const clang::NamedDecl &decl, const clang::ASTContext &ctx, bool derives_from_target,
                                    const clang::Module *module_unit = nullptr);

// Literals with the exact value. Returns nothing for values that C++ has no
// literal for. The caller converts them to the type it needs.
[[nodiscard]] std::optional<std::string> print_mock_integer(const llvm::APSInt &value);
[[nodiscard]] std::optional<std::string> print_mock_floating(const llvm::APFloat &value, clang::QualType type);

} // namespace gentest::codegen
