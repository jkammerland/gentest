load(
    "//build_defs:gentest.bzl",
    _GentestGeneratedInfo = "GentestGeneratedInfo",
    _gentest_add_mocks_modules = "gentest_add_mocks_modules",
    _gentest_add_mocks = "gentest_add_mocks",
    _gentest_attach_codegen_modules = "gentest_attach_codegen_modules",
    _gentest_attach_codegen = "gentest_attach_codegen",
    _gentest_death_test = "gentest_death_test",
    _gentest_suite = "gentest_suite",
)
load(
    "//bazel:toolchain.bzl",
    _gentest_codegen_toolchain = "gentest_codegen_toolchain",
)

GentestGeneratedInfo = _GentestGeneratedInfo
gentest_add_mocks_modules = _gentest_add_mocks_modules
gentest_add_mocks = _gentest_add_mocks
gentest_attach_codegen_modules = _gentest_attach_codegen_modules
gentest_attach_codegen = _gentest_attach_codegen
gentest_death_test = _gentest_death_test
gentest_suite = _gentest_suite
gentest_codegen_toolchain = _gentest_codegen_toolchain

# Keep existing BUILD files working through the 2.x series.
gentest_add_mocks_textual = gentest_add_mocks
gentest_attach_codegen_textual = gentest_attach_codegen
