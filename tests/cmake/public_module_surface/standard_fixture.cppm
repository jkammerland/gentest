module;

#include <variant>

export module public_module_surface.standard_fixture;

import gentest;

export namespace public_module_surface::standard_fixture {

[[gentest::test]] void visit(std::variant<int, long> &value) { gentest::expect_eq(value.index(), 0U); }

} // namespace public_module_surface::standard_fixture
