module;

export module gentest.story034.hidden_parameter;

import gentest;

namespace story034_hidden_parameter {

namespace detail {

inline constexpr int hidden_value = 7;

template <typename T> constexpr T make() { return T{1}; }

} // namespace detail

export [[using gentest: test("module_registration/hidden_parameter"), parameters(value, detail::hidden_value)]]
void hidden_parameter(int value) {
    gentest::asserts::EXPECT_EQ(value, 7);
}

export [[using gentest: test("module_registration/hidden_template_call"), parameters(value, detail::template make<int>())]]
void hidden_template_call(int value) {
    gentest::asserts::EXPECT_EQ(value, 1);
}

} // namespace story034_hidden_parameter
