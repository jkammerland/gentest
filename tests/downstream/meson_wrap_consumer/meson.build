project('gentest_downstream_wrap_consumer', 'cpp', default_options: ['cpp_std=c++20'])

fs = import('fs')

gentest_codegen_path = get_option('gentest_codegen_path')
gentest_codegen_host_clang = get_option('gentest_codegen_host_clang')
if gentest_codegen_path == '' or gentest_codegen_host_clang == ''
  error('gentest downstream Meson wrap consumer requires gentest_codegen_path and gentest_codegen_host_clang')
endif
if not fs.is_absolute(gentest_codegen_path)
  gentest_codegen_path = join_paths(meson.project_source_root(), gentest_codegen_path)
endif
if not fs.is_absolute(gentest_codegen_host_clang)
  gentest_codegen_host_clang = join_paths(meson.project_source_root(), gentest_codegen_host_clang)
endif
gentest_sp = subproject(
  'gentest',
  default_options: [
    'build_self_tests=false',
    'codegen_path=' + gentest_codegen_path,
    'codegen_host_clang=' + gentest_codegen_host_clang,
  ],
)

mock_inputs = [
  {
    'name': 'gentest_downstream_textual_mocks',
    'id': 'downstream_textual_mocks',
    'kind': get_option('legacy') ? 'textual' : 'headers',
    'defs': 'tests/header_mock_defs.hpp',
    'public_header': 'gentest_downstream_mocks.hpp',
    'source_includes': ['tests'],
  },
]

suite_inputs = [
  {
    'name': 'gentest_downstream_textual',
    'id': 'downstream_textual',
    'incremental': true,
    'source': 'tests/cases.cpp',
    'declaration_headers': ['tests/cases.hpp'],
    'main': files('tests/main.cpp'),
    'source_includes': ['tests'],
    'mocks': ['gentest_downstream_textual_mocks'],
    'test_name': 'meson_downstream_textual',
  },
  {
    'name': 'gentest_downstream_header_only',
    'id': 'downstream_header_only',
    'declaration_headers': ['tests/header_only_cases.hpp', 'tests/death_cases.hpp'],
    'source_includes': ['tests'],
    'test_name': 'meson_downstream_header_only',
    'death_tests': [
      {'case': 'downstream/death/exit', 'name': 'downstream_death_exit', 'expect': 'fatal input 42', 'timeout_ms': 10000},
      {'case': 'downstream/death/skip', 'name': 'downstream_death_skip'},
    ],
  } + (get_option('incremental') ? {} : {'incremental': false}),
]

if get_option('legacy')
  assert(gentest_sp.get_variable('gentest_textual_mock_anchor_template').length() == 1)
  gentest_textual_mocks = mock_inputs
  gentest_textual_suites = suite_inputs
  subdir('subprojects/gentest/meson/textual')
  prefix = 'gentest_textual_'
else
  gentest_mocks = mock_inputs
  gentest_suites = suite_inputs
  subdir('subprojects/gentest/meson')
  prefix = 'gentest_'
endif

foreach key : ['suite_targets', 'suite_codegen_targets']
  assert(get_variable(prefix + key).keys().length() == 2)
  assert(get_variable(prefix + key).has_key('gentest_downstream_header_only'))
endforeach
foreach key : ['mock_targets', 'mock_codegen_targets', 'mock_codegen_dependencies', 'mock_public_headers']
  assert(get_variable(prefix + key).has_key('gentest_downstream_textual_mocks'))
endforeach
