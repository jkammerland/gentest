project('gentest', 'cpp', version: '2.9.0', default_options: ['cpp_std=c++20'])

cpp = meson.get_compiler('cpp')
fs = import('fs')
py = import('python').find_installation('python3')

inc = include_directories('include', 'tests', 'third_party/include')
build_inc = include_directories('.')

# Resolve the repo-local codegen path early so non-CMake backends can also reuse
# the generator binary from a nearby host build.
codegen_opt = get_option('codegen_path')
if codegen_opt == ''
  if host_machine.system() == 'windows'
    codegen_opt = join_paths(meson.project_source_root(), 'build', 'host-codegen', 'tools', 'gentest_codegen.exe')
  else
    codegen_opt = join_paths(meson.project_source_root(), 'build', 'host-codegen', 'tools', 'gentest_codegen')
  endif
elif not fs.is_absolute(codegen_opt)
  codegen_opt = join_paths(meson.project_source_root(), codegen_opt)
endif
codegen = codegen_opt

codegen_host_clang_opt = get_option('codegen_host_clang')
if codegen_host_clang_opt != '' and not fs.is_absolute(codegen_host_clang_opt)
  codegen_host_clang_opt = join_paths(meson.project_source_root(), codegen_host_clang_opt)
endif
codegen_host_clang = codegen_host_clang_opt

codegen_tool_args = []
gentest_codegen_dependencies = []
if codegen_host_clang != ''
  codegen_tool_args += ['--host-clang', codegen_host_clang]
  gentest_codegen_dependencies += [codegen_host_clang]
endif
gentest_codegen = codegen
gentest_codegen_tool_args = codegen_tool_args

# Share one capability check between self-tests and downstream suites.
gentest_registration_option = '--textual-registration-output'
gentest_incremental_args = []
if fs.is_file(codegen)
  codegen_help = run_command(codegen, '--help', check: false)
  if codegen_help.returncode() == 0
    if codegen_help.stdout().contains('--header-registration-output=')
      gentest_registration_option = '--header-registration-output'
    endif
    if codegen_help.stdout().contains('--incremental ')
      gentest_incremental_args = ['--incremental']
    endif
  endif
endif

fmt_dep = dependency('fmt', required: false, method: 'pkg-config')
pkg_config = find_program('pkg-config', 'pkgconf', required: false)
fmt_pkgconfig_include_dirs = []
if fmt_dep.found() and pkg_config.found()
  fmt_pkgconfig_cflags_cmd = run_command(pkg_config, '--cflags-only-I', 'fmt', check: true)
  foreach arg : fmt_pkgconfig_cflags_cmd.stdout().strip().split()
    if arg.startswith('-I')
      fmt_pkgconfig_include_dirs += [arg.substring(2)]
    endif
  endforeach
endif
fmt_fallback_include_cmd = run_command(
  py,
  '-c',
  '''import os, sys
source_root = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 and sys.argv[1] else ''
codegen = os.path.abspath(sys.argv[2]) if len(sys.argv) > 2 and sys.argv[2] else ''
parent = os.path.dirname(os.path.dirname(codegen)) if codegen else ''
candidates = []
if parent:
    candidates.append(os.path.join(parent, '_deps', 'fmt-src', 'include'))
for candidate in candidates:
    if os.path.isdir(candidate):
        # First line: the spelling include_directories() accepts (relative when
        # inside the source tree). Second line: the absolute path for tools that
        # do not run from the source root.
        if source_root and os.path.commonpath([source_root, candidate]) == source_root:
            print(os.path.relpath(candidate, source_root))
        else:
            print(candidate)
        print(candidate)
        break
''',
  meson.project_source_root(),
  codegen,
  check: true
)
fmt_fallback_include_dir = ''
# Absolute spelling of the same directory. Codegen runs from the build
# directory, so it must not be handed the source-relative one.
fmt_fallback_include_path = ''
fmt_fallback_include_lines = fmt_fallback_include_cmd.stdout().strip().split('\n')
if fmt_fallback_include_lines.length() == 2
  fmt_fallback_include_dir = fmt_fallback_include_lines[0].strip()
  fmt_fallback_include_path = fmt_fallback_include_lines[1].strip()
endif
use_fmt_fallback = not fmt_dep.found() and fmt_fallback_include_dir != ''
project_includes = [inc]
# Consumers of the exported dependencies compile gentest headers that include fmt.
gentest_dep_includes = [include_directories('include')]
if use_fmt_fallback
  project_includes += [include_directories(fmt_fallback_include_dir)]
  gentest_dep_includes += [include_directories(fmt_fallback_include_dir)]
endif

# Build the runtime as a static library (compiled, not header-only)
runtime_cargs = ['-DFMT_HEADER_ONLY']
runtime_cargs += cpp.get_supported_arguments(['-Wno-attributes'])
if fmt_dep.found()
  runtime_deps = [fmt_dep]
else
  runtime_deps = []
endif

gentest_public_include = include_directories('include')
gentest_public_include_path = join_paths(meson.current_source_dir(), 'include')
gentest_mock_anchor_template = files('meson/textual/mock_anchor.cpp.in')
gentest_textual_mock_anchor_template = gentest_mock_anchor_template
gentest_third_party_include = include_directories('third_party/include')
gentest_third_party_include_path = join_paths(meson.current_source_dir(), 'third_party', 'include')

# Compile the fallback escape separately, even when the runtime enables unity/LTO.
bench_escape_cargs = []
if cpp.get_id() == 'msvc'
  bench_escape_cargs = ['/GL-']
elif cpp.get_id() in ['gcc', 'clang', 'apple-clang', 'clang-cl']
  bench_escape_cargs = ['-fno-lto']
endif
libgentest_bench_escape = static_library(
  'gentest_bench_escape',
  'src/bench_util.cpp',
  include_directories: gentest_public_include,
  cpp_args: bench_escape_cargs,
  override_options: ['b_lto=false', 'unity=off'],
)

libgentest_notifications = static_library(
  'gentest_notifications',
  'src/notification.cpp',
  include_directories: gentest_public_include,
)
gentest_notifications_dep = declare_dependency(
  include_directories: gentest_public_include,
  link_with: libgentest_notifications,
)

# The supervisor and the suite run on the same test platform.
thread_dep = dependency('threads')
supervisor_dependencies = [gentest_notifications_dep, thread_dep]
if host_machine.system() == 'windows'
  supervisor_process = 'tools/supervise/process_windows.cpp'
  shell32 = cpp.find_library('shell32')
  supervisor_dependencies += [shell32]
  runtime_deps += [shell32, cpp.find_library('advapi32')]
else
  supervisor_process = 'tools/supervise/process_posix.cpp'
endif
gentest_supervise = executable(
  'gentest_supervise',
  ['tools/supervise/main.cpp', supervisor_process, 'src/death_watchdog.cpp'],
  include_directories: include_directories('src'),
  dependencies: supervisor_dependencies,
  build_by_default: false,
)

native_services = host_machine.system() in ['linux', 'darwin', 'windows']
if native_services
  libgentest_process = static_library(
    'gentest_process',
    ['tools/supervise/process.cpp', supervisor_process],
    include_directories: gentest_public_include,
    dependencies: thread_dep,
    build_by_default: false,
  )
  gentest_process_dep = declare_dependency(
    include_directories: gentest_public_include,
    link_with: libgentest_process,
    dependencies: thread_dep,
  )

  udp_relay_dependencies = [thread_dep]
  if host_machine.system() == 'windows'
    udp_relay_dependencies += cpp.find_library('ws2_32')
  endif
  libgentest_udp_relay = static_library(
    'gentest_udp_relay',
    ['src/udp_lane.cpp', 'src/udp_relay.cpp'],
    include_directories: gentest_public_include,
    dependencies: udp_relay_dependencies,
    build_by_default: false,
  )
  gentest_udp_relay_dep = declare_dependency(
    include_directories: gentest_public_include,
    link_with: libgentest_udp_relay,
    dependencies: udp_relay_dependencies,
  )

  libgentest_notifications_native = static_library(
    'gentest_notifications_native',
    'src/notification_native.cpp',
    dependencies: [gentest_notifications_dep, thread_dep],
    build_by_default: false,
  )
  gentest_notifications_native_dep = declare_dependency(
    link_with: libgentest_notifications_native,
    dependencies: [gentest_notifications_dep, thread_dep],
  )
endif

# Private to the runtime: a test program may use another version of it.
cbor_tags_include = include_directories('third_party/cbor_tags/include', is_system: true)
team_system_source = host_machine.system() == 'windows' ? 'src/team/system_windows.cpp' : 'src/team/system_posix.cpp'
libgentest_runtime = static_library(
  'gentest_runtime',
  [
    'src/async.cpp',
    'src/bench_stats.cpp',
    'src/benchmark.cpp',
    'src/context_api.cpp',
    'src/death_watchdog.cpp',
    'src/framework_events.cpp',
    'src/recording.cpp',
    'src/recording_report.cpp',
    'src/log_sink.cpp',
    'src/output_capture.cpp',
    'src/runtime_context.cpp',
    'src/runner_async_executor.cpp',
    'src/runner_async_scheduler.cpp',
    'src/runner_async_state.cpp',
    'src/runner_async_status_renderer.cpp',
    'src/runner_case_result.cpp',
    'src/runner_case_invoker.cpp',
    'src/runner_cli.cpp',
    'src/runner_debug.cpp',
    'src/runner_fixture_runtime.cpp',
    'src/runner_measured_attachments.cpp',
    'src/runner_measured_executor.cpp',
    'src/runner_measured_format.cpp',
    'src/runner_measured_report.cpp',
    'src/runner_measured_report_output.cpp',
    'src/runner_impl.cpp',
    'src/runner_orchestrator.cpp',
    'src/runner_output.cpp',
    'src/runner_replay.cpp',
    'src/runner_reporting.cpp',
    'src/runner_reporting_allure.cpp',
    'src/runner_selector.cpp',
    'src/runner_test_executor.cpp',
    'src/runner_test_plan.cpp',
    'src/team/member.cpp',
    'src/team/supervisor.cpp',
    'src/team/team.cpp',
    'src/team/wire.cpp',
    team_system_source,
    'src/temporary_directory.cpp',
  ],
  objects: libgentest_bench_escape.extract_all_objects(recursive: false),
  link_with: libgentest_notifications,
  include_directories: [project_includes, cbor_tags_include],
  cpp_args: runtime_cargs + ['-DGENTEST_VERSION_STR="@0@"'.format(meson.project_version())],
  dependencies: runtime_deps,
)

libgentest_main = static_library(
  'gentest_main',
  ['src/gentest_main.cpp'],
  include_directories: project_includes,
  cpp_args: runtime_cargs,
  dependencies: runtime_deps,
)

gentest_runtime_dep = declare_dependency(
  include_directories: gentest_dep_includes,
  compile_args: runtime_cargs,
  dependencies: runtime_deps,
  link_with: libgentest_runtime,
)
gentest_main_dep = declare_dependency(
  include_directories: gentest_dep_includes,
  compile_args: runtime_cargs,
  dependencies: runtime_deps,
  link_with: libgentest_main,
)
gentest_dep = declare_dependency(
  include_directories: gentest_dep_includes,
  compile_args: runtime_cargs,
  dependencies: runtime_deps,
  link_with: [libgentest_main, libgentest_runtime],
)
meson.override_dependency('gentest', gentest_dep)

# Helper to attach code generation via an external generator binary.
# Configure the generator path via the Meson option `-Dcodegen_path=...`.
# When the target compiler is not Clang, pass a separate repo-local host Clang
# via `-Dcodegen_host_clang=...`.
# Example:
#   meson setup build/meson -Dcodegen_path=build/host-codegen/tools/gentest_codegen \
#     -Dcodegen_host_clang=/opt/llvm/bin/clang++
#   meson compile -C build/meson

clang_args = [
  '-std=c++20',
  '-DGENTEST_CODEGEN=1',
  '-DFMT_HEADER_ONLY',
  '-Wno-unknown-attributes',
  '-Wno-attributes',
  '-Wno-unknown-warning-option',
  '-I@0@'.format(join_paths(meson.project_source_root(), 'include')),
  '-I@0@'.format(join_paths(meson.project_source_root(), 'tests')),
  '-I@0@'.format(join_paths(meson.project_source_root(), 'third_party', 'include')),
]
foreach fmt_include_dir : fmt_pkgconfig_include_dirs
  clang_args += ['-I@0@'.format(fmt_include_dir)]
endforeach
if use_fmt_fallback
  clang_args += ['-I@0@'.format(fmt_fallback_include_path)]
endif
if get_option('build_self_tests')
  if native_services
    process_smoke = executable('gentest_process_smoke', 'tests/process_owner/standalone.cpp',
                               dependencies: gentest_process_dep)
    udp_relay_smoke = executable('gentest_udp_relay_smoke', 'tests/udp_relay/standalone.cpp',
                                 dependencies: gentest_udp_relay_dep)
    native_smoke = executable('gentest_notifications_native_smoke', 'examples/13_notifications/native.cpp',
                              dependencies: gentest_notifications_native_dep)
    test('meson_process', process_smoke)
    test('meson_udp_relay', udp_relay_smoke)
    test('meson_notifications_native', native_smoke)

    team_smoke = executable('gentest_team_smoke', 'tests/team/standalone.cpp',
                            include_directories: project_includes,
                            link_with: libgentest_runtime,
                            dependencies: runtime_deps)
    test('meson_team', team_smoke)
  endif

  tests_suites = ['unit', 'integration', 'fixtures', 'skiponly']
# Track the headers each scan actually reads through its depfile.
foreach s : tests_suites
  out_dir = meson.current_build_dir()
  registration_cpp = 'tu_0000_@0@_cases.header_registration.gentest.cpp'.format(s)
  registration_depfile = 'gentest_@0@_meson.gentest.d'.format(s)
  registration_manifest = 'gentest_@0@_meson.artifact_manifest.json'.format(s)
  owner_source = join_paths(meson.project_source_root(), 'tests', s, 'cases.cpp')
  gen = custom_target(
    'gen_@0@'.format(s),
    output: [registration_cpp, registration_manifest],
    input: [owner_source],
    command: [
      codegen,
      '--source-root', meson.project_source_root(),
      '--tu-out-dir', out_dir,
      gentest_registration_option, join_paths(out_dir, registration_cpp),
      '--scan-slot-kind', 'authored-tu',
      '--depfile', join_paths(out_dir, registration_depfile),
      '--artifact-manifest', join_paths(out_dir, registration_manifest),
      '--compile-context-id', 'gentest_@0@_meson:@1@'.format(s, owner_source),
      codegen_tool_args,
      '@INPUT0@',
      '--',
      clang_args,
    ],
    depend_files: gentest_codegen_dependencies,
    depfile: registration_depfile,
    build_by_default: true
  )

  exe = executable(
    'gentest_@0@_meson'.format(s),
    [owner_source, gen[0]],
    include_directories: project_includes,
    link_with: [libgentest_main, libgentest_runtime],
    cpp_args: runtime_cargs,
    dependencies: runtime_deps
  )

  test('meson_@0@'.format(s), exe, args: ['--fail-on-empty'])
endforeach

consumer_mock_out_dir = meson.current_build_dir()
consumer_mock_defs = join_paths(meson.project_source_root(), 'tests', 'consumer', 'header_mock_defs.hpp')
consumer_mock_anchor_cpp = 'consumer_header_mocks_anchor.cpp'
consumer_mock_depfile = 'consumer_header_mocks_mock_codegen.d'
consumer_mock_tu_h = 'consumer_header_mocks.gentest.h'
consumer_mock_registry_h = 'consumer_header_mocks_mock_registry.hpp'
consumer_mock_impl_h = 'consumer_header_mocks_mock_impl.hpp'
consumer_mock_domain_registry_h = 'consumer_header_mocks_mock_registry__domain_0000_header.hpp'
consumer_mock_domain_impl_h = 'consumer_header_mocks_mock_impl__domain_0000_header.hpp'
consumer_mock_public_h = 'gentest_consumer_mocks.hpp'
consumer_mock_anchor_config = configuration_data()
consumer_mock_anchor_config.set('GENTEST_MOCK_PUBLIC_HEADER', consumer_mock_public_h)
consumer_mock_anchor = configure_file(
  input: gentest_mock_anchor_template,
  output: consumer_mock_anchor_cpp,
  configuration: consumer_mock_anchor_config,
)

consumer_mocks = custom_target(
  'gen_consumer_header_mocks',
  output: [
    consumer_mock_registry_h,
    consumer_mock_impl_h,
    consumer_mock_domain_registry_h,
    consumer_mock_domain_impl_h,
    consumer_mock_public_h,
    consumer_mock_tu_h,
  ],
  input: [
    consumer_mock_defs,
  ],
  command: [
    codegen,
    '--source-root', meson.project_source_root(),
    '--tu-out-dir', consumer_mock_out_dir,
    '--tu-header-output', join_paths(consumer_mock_out_dir, consumer_mock_tu_h),
    '--mock-registry', join_paths(consumer_mock_out_dir, consumer_mock_registry_h),
    '--mock-impl', join_paths(consumer_mock_out_dir, consumer_mock_impl_h),
    '--mock-domain-registry-output', join_paths(consumer_mock_out_dir, consumer_mock_domain_registry_h),
    '--mock-domain-impl-output', join_paths(consumer_mock_out_dir, consumer_mock_domain_impl_h),
    '--mock-public-header', join_paths(consumer_mock_out_dir, consumer_mock_public_h),
    '--discover-mocks',
    '--depfile', join_paths(consumer_mock_out_dir, consumer_mock_depfile),
    codegen_tool_args,
    '@INPUT0@',
    '--',
    clang_args,
    '-include', 'gentest/mock.h',
  ],
  depend_files: gentest_codegen_dependencies,
  depfile: consumer_mock_depfile,
  build_by_default: true
)
consumer_mock_codegen_dep = declare_dependency(sources: consumer_mocks)

consumer_mock_lib = static_library(
  'gentest_consumer_header_mocks_meson',
  [consumer_mock_anchor, consumer_mocks],
  include_directories: project_includes + [build_inc],
  cpp_args: runtime_cargs,
  dependencies: runtime_deps,
  link_with: [libgentest_runtime],
)

consumer_registration_cpp = 'tu_0000_consumer_header_cases.header_registration.gentest.cpp'
consumer_registration_depfile = 'gentest_consumer_header_meson.gentest.d'
consumer_registration_manifest = 'gentest_consumer_header_meson.artifact_manifest.json'
consumer_owner_source = join_paths(meson.project_source_root(), 'tests', 'consumer', 'cases.cpp')
consumer_codegen = custom_target(
  'gen_consumer_header_cases',
  output: [consumer_registration_cpp, consumer_registration_manifest],
  input: [consumer_owner_source, consumer_mocks],
  command: [
    codegen,
    '--source-root', meson.project_source_root(),
    '--tu-out-dir', meson.current_build_dir(),
    gentest_registration_option, join_paths(meson.current_build_dir(), consumer_registration_cpp),
    '--scan-slot-kind', 'authored-tu',
    '--depfile', join_paths(meson.current_build_dir(), consumer_registration_depfile),
    '--artifact-manifest', join_paths(meson.current_build_dir(), consumer_registration_manifest),
    '--compile-context-id', 'gentest_consumer_header_meson:@0@'.format(consumer_owner_source),
    codegen_tool_args,
    '@INPUT0@',
    '--',
    '-I@0@'.format(meson.current_build_dir()),
    clang_args,
  ],
  depend_files: gentest_codegen_dependencies,
  depfile: consumer_registration_depfile,
  build_by_default: true
)

consumer_exe = executable(
  'gentest_consumer_header_meson',
  [consumer_owner_source, consumer_codegen[0], 'tests/consumer/main.cpp'],
  include_directories: project_includes + [build_inc],
  link_with: [libgentest_main, libgentest_runtime, consumer_mock_lib],
  cpp_args: runtime_cargs,
  dependencies: runtime_deps + [consumer_mock_codegen_dep]
)

test('meson_consumer_header', consumer_exe)

death_probe = executable('gentest_death_probe', 'tests/death_supervisor/probe.cpp', dependencies: gentest_runtime_dep)
test('meson_death', gentest_supervise, args: ['--case', 'probe/death', '--expect', 'fatal diagnostic', '--', death_probe])

# Convenience: run the CMake-based cross-compile POC from Meson.
bash = find_program('bash', required: false)
if bash.found()
  run_target(
    'poc_cross_aarch64_qemu',
    command: [bash, join_paths(meson.project_source_root(), 'scripts', 'poc_cross_aarch64_qemu.sh')]
  )
  run_target(
    'poc_cross_riscv64_qemu',
    command: [bash, join_paths(meson.project_source_root(), 'scripts', 'poc_cross_riscv64_qemu.sh')]
  )
endif
endif
