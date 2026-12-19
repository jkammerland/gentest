_gentest_project_check(buildsystems_linux_workflow_contract CheckBuildsystemsLinuxWorkflowContract cmake)
set_property(TEST gentest_buildsystems_linux_workflow_contract APPEND PROPERTY LABELS "contract")

_gentest_project_check(native_buildsystem_contract CheckNativeBuildsystemContract cmake)
set_property(TEST gentest_native_buildsystem_contract APPEND PROPERTY LABELS "contract")

_gentest_project_check(meson_header_fmt_fallback CheckMesonHeaderFmtFallback cmake)
set_property(TEST gentest_meson_header_fmt_fallback APPEND PROPERTY LABELS "meson")

_gentest_project_check(meson_wrap_consumer CheckMesonWrapConsumer cmake)
set_property(TEST gentest_meson_wrap_consumer APPEND PROPERTY LABELS "meson")

_gentest_project_check(xmake_header_consumer_registration CheckXmakeHeaderConsumerRegistration cmake)
set_property(TEST gentest_xmake_header_consumer_registration APPEND PROPERTY LABELS "xmake")
set_property(TEST gentest_xmake_header_consumer_registration PROPERTY RESOURCE_LOCK "xmake")

_gentest_project_check(xmake_header_consumer CheckXmakeHeaderConsumer cmake)
set_property(TEST gentest_xmake_header_consumer APPEND PROPERTY LABELS "xmake")
set_property(TEST gentest_xmake_header_consumer PROPERTY RESOURCE_LOCK "xmake")

_gentest_project_check(xmake_module_consumer CheckXmakeModuleConsumer cmake)
set_property(TEST gentest_xmake_module_consumer APPEND PROPERTY LABELS "xmake" "modules")
set_property(TEST gentest_xmake_module_consumer PROPERTY RESOURCE_LOCK "xmake")

if(UNIX)
    find_program(_gentest_xmake_root_test_program NAMES xmake)
    if(_gentest_xmake_root_test_program)
        add_test(NAME gentest_xmake_shallow_root_resolution
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_xmake_root_resolution.py
                ${_gentest_xmake_root_test_program}
                ${PROJECT_SOURCE_DIR})
        set_property(TEST gentest_xmake_shallow_root_resolution APPEND PROPERTY LABELS "xmake")
    endif()
endif()

_gentest_project_check(xmake_xrepo_consumer CheckXmakeXrepoConsumer cmake)
set_property(TEST gentest_xmake_xrepo_consumer APPEND PROPERTY LABELS "xmake")
set_property(TEST gentest_xmake_xrepo_consumer PROPERTY RESOURCE_LOCK "xmake")

_gentest_project_check(bazel_header_consumer CheckBazelHeaderConsumer cmake)

_gentest_project_check(bazel_module_consumer CheckBazelModuleConsumer cmake)

_gentest_project_check(bazel_bzlmod_consumer CheckBazelBzlmodConsumer cmake)

_gentest_project_check(bazel_codegen_action_cache CheckBazelCodegenActionCache bazel)

_gentest_project_check(bazel_exec_tool_staging CheckBazelExecToolStaging contract)
set_property(TEST gentest_bazel_exec_tool_staging APPEND PROPERTY LABELS "bazel")

_gentest_project_check(bazel_helpers_use_configured_toolchain CheckBazelHelperConfiguredToolchain contract)

_gentest_project_check(bazel_consumer_support CheckBazelConsumerSupport contract)

_gentest_project_check(bazel_module_embed_flag_contract CheckBazelModuleEmbedFlagContract contract)
set_property(TEST gentest_bazel_module_embed_flag_contract APPEND PROPERTY LABELS "bazel" "modules" "contract")

_gentest_project_check(module_doc_contract CheckModuleDocContract contract)
set_property(TEST gentest_module_doc_contract APPEND PROPERTY LABELS "modules" "docs")

_gentest_project_check(examples_doc_contract CheckExamplesContract contract)
set_property(TEST gentest_examples_doc_contract APPEND PROPERTY LABELS "docs" "examples" "modules")

_gentest_project_check(syntax_sensitive_regression_fixtures CheckSyntaxSensitiveRegressionFixtures contract)
set_property(TEST gentest_syntax_sensitive_regression_fixtures APPEND PROPERTY LABELS "modules" "codegen")

_gentest_project_check(non_cmake_module_contract CheckNonCmakeModuleContract cmake)
set_property(TEST gentest_non_cmake_module_contract APPEND PROPERTY LABELS "contract")
