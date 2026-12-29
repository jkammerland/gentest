project('shop', 'cpp', default_options: ['cpp_std=c++20'])

# Meson finds gentest in subprojects/gentest, or downloads it with gentest.wrap.
gentest_sp = subproject('gentest', default_options: ['build_self_tests=false'])

gentest_mocks = [
  {
    'name': 'shop_mocks',
    'defs': 'tests/mocks.hpp',
    'public_header': 'shop_mocks.hpp',
    'source_includes': ['tests'],
  },
]

# Each suite is one program and one Meson test.
gentest_suites = [
  {
    'name': 'hello_tests',
    'declaration_headers': ['tests/hello.hpp'],
    'source_includes': ['tests'],
  },
  {
    'name': 'checkout_tests',
    'declaration_headers': ['tests/checkout.hpp'],
    'source_includes': ['tests'],
    'mocks': ['shop_mocks'],
  },
]

# Create the targets described above.
subdir('subprojects/gentest/meson')
