set_project("gentest")
-- Keep in sync with CMakeLists.txt (checked by gentest_vcpkg_manifest_metadata).
local gentest_version = "2.8.0"
set_version(gentest_version)
set_languages("cxx20")
set_policy("build.ccache", false)

add_rules("mode.debug", "mode.release")
add_requires("fmt")

local project_root = os.scriptdir()
local codegen_project_root = project_root
local xmake_file = path.join(project_root, "xmake.lua")
if os.islink and os.readlink then
    local ok, resolved_xmake = pcall(os.readlink, xmake_file)
    if ok and resolved_xmake and resolved_xmake ~= "" then
        codegen_project_root = path.directory(resolved_xmake)
    end
end
local incdirs = {"include", "tests", "third_party/include"}
local gentest_common_defines = {"FMT_HEADER_ONLY"}
-- The validated checked-in Xmake path uses Clang, including on Windows.
-- Keep the common warning suppression in Clang/GNU form here instead of
-- forcing MSVC-only /wd flags into clang++ builds.
local gentest_common_cxxflags = {"-Wno-attributes"}

local function current_gen_root()
    local buildir = get_config("builddir") or get_config("buildir") or "build"
    if is_host("windows") then
        local plat = get_config("plat") or os.host()
        local arch = get_config("arch") or os.arch()
        local mode = get_config("mode") or "release"
        return path.join(buildir, "g", plat, arch, mode == "debug" and "d" or "r")
    end
    local plat = get_config("plat") or os.host()
    local arch = get_config("arch") or os.arch()
    local mode = get_config("mode") or "release"
    return path.join(buildir, "gen", plat, arch, mode)
end

local enable_module_targets = os.getenv("GENTEST_XMAKE_SKIP_MODULE_TARGETS") ~= "1"

includes("xmake/gentest.lua")
gentest_configure({
    project_root = project_root,
    codegen_project_root = codegen_project_root,
    incdirs = incdirs,
    gentest_common_defines = gentest_common_defines,
    gentest_common_cxxflags = gentest_common_cxxflags,
})

target("gentest_notifications")
    set_kind("static")
    gentest_apply_windows_llvm_toolchain()
    add_files("src/notification.cpp")
    add_includedirs("include", {public = true})
    add_cxxflags(table.unpack(gentest_common_cxxflags), {force = true})

local process_backend = is_plat("windows", "mingw") and "tools/supervise/process_windows.cpp" or "tools/supervise/process_posix.cpp"
if is_plat("linux", "macosx", "windows", "mingw") then
    target("gentest_process")
        set_kind("static")
        gentest_apply_windows_llvm_toolchain()
        add_files("tools/supervise/process.cpp", process_backend)
        add_includedirs("include", {public = true})
        if is_plat("linux", "mingw") then
            add_syslinks("pthread", {public = true})
        end

    target("gentest_udp_relay")
        set_kind("static")
        gentest_apply_windows_llvm_toolchain()
        add_files("src/udp_lane.cpp", "src/udp_relay.cpp")
        add_includedirs("include", {public = true})
        if is_plat("windows", "mingw") then
            add_syslinks("ws2_32", {public = true})
        end
        if is_plat("linux", "mingw") then
            add_syslinks("pthread", {public = true})
        end

    target("gentest_notifications_native")
        set_kind("static")
        gentest_apply_windows_llvm_toolchain()
        add_files("src/notification_native.cpp")
        add_deps("gentest_notifications", {public = true})
        if is_plat("linux", "mingw") then
            add_syslinks("pthread", {public = true})
        end

    target("gentest_process_smoke")
        set_kind("binary")
        gentest_apply_windows_llvm_toolchain()
        add_files("tests/process_owner/standalone.cpp")
        add_deps("gentest_process")

    target("gentest_udp_relay_smoke")
        set_kind("binary")
        gentest_apply_windows_llvm_toolchain()
        add_files("tests/udp_relay/standalone.cpp")
        add_deps("gentest_udp_relay")

    target("gentest_notifications_native_smoke")
        set_kind("binary")
        gentest_apply_windows_llvm_toolchain()
        add_files("examples/13_notifications/native.cpp")
        add_deps("gentest_notifications_native")
end

target("gentest_supervise")
    set_kind("binary")
    set_default(false)
    gentest_apply_windows_llvm_toolchain()
    add_files("tools/supervise/main.cpp", process_backend, "src/death_watchdog.cpp")
    add_includedirs("src")
    add_deps("gentest_notifications")
    if is_plat("windows", "mingw") then
        add_syslinks("shell32")
    end
    if is_plat("linux", "mingw") then
        add_syslinks("pthread")
    end

target("gentest_runtime")
    set_kind("static")
    gentest_apply_windows_llvm_toolchain()
    add_packages("fmt")
    add_deps("gentest_notifications", {public = true})
    if is_plat("windows", "mingw") then
        add_syslinks("advapi32", "shell32", {public = true})
    end
    add_files("src/async.cpp")
    add_files("src/bench_stats.cpp")
    add_files("src/bench_util.cpp", {unity_ignored = true})
    add_files("src/benchmark.cpp")
    add_files("src/context_api.cpp")
    add_files("src/death_watchdog.cpp")
    add_files("src/framework_events.cpp")
    add_files("src/recording.cpp", "src/recording_report.cpp")
    add_files("src/log_sink.cpp")
    add_files("src/output_capture.cpp")
    add_files("src/runtime_context.cpp")
    add_files("src/runner_async_executor.cpp")
    add_files("src/runner_async_scheduler.cpp")
    add_files("src/runner_async_state.cpp")
    add_files("src/runner_async_status_renderer.cpp")
    add_files("src/runner_case_result.cpp")
    add_files("src/runner_case_invoker.cpp")
    add_files("src/runner_cli.cpp")
    add_files("src/runner_debug.cpp")
    add_files("src/runner_fixture_runtime.cpp")
    add_files("src/runner_measured_attachments.cpp")
    add_files("src/runner_measured_executor.cpp")
    add_files("src/runner_measured_format.cpp")
    add_files("src/runner_measured_report.cpp")
    add_files("src/runner_measured_report_output.cpp")
    add_files("src/runner_impl.cpp")
    add_files("src/runner_orchestrator.cpp")
    add_files("src/runner_output.cpp")
    add_files("src/runner_replay.cpp")
    add_files("src/runner_reporting.cpp")
    add_files("src/runner_reporting_allure.cpp")
    add_files("src/runner_selector.cpp")
    add_files("src/runner_test_executor.cpp")
    add_files("src/runner_test_plan.cpp")
    add_files("src/team/member.cpp", "src/team/supervisor.cpp", "src/team/team.cpp", "src/team/wire.cpp")
    add_files(is_plat("windows", "mingw") and "src/team/system_windows.cpp" or "src/team/system_posix.cpp")
    add_files("src/temporary_directory.cpp")
    -- Private to the runtime: a test program may use another version of it.
    add_sysincludedirs("third_party/cbor_tags/include")
    add_includedirs(incdirs)
    add_defines(gentest_common_defines)
    add_defines("GENTEST_VERSION_STR=\"" .. gentest_version .. "\"")
    add_cxxflags(table.unpack(gentest_common_cxxflags), {force = true})

    -- Source flags follow target flags, so the escape stays opaque under LTO.
    on_config(function (target)
        local _, compiler = target:tool("cxx")
        if compiler == "cl" then
            target:fileconfig_add("src/bench_util.cpp", {force = {cxxflags = {"/GL-"}}})
        elseif compiler == "gcc" or compiler == "gxx" or compiler == "clang" or compiler == "clangxx" or compiler == "clang_cl" then
            target:fileconfig_add("src/bench_util.cpp", {force = {cxxflags = {"-fno-lto"}}})
        end
    end)

if enable_module_targets then
    target("gentest")
        set_kind("static")
        gentest_apply_windows_llvm_toolchain()
        add_packages("fmt")
        add_includedirs(incdirs, {public = true})
        add_defines(gentest_common_defines)
        add_cxxflags(table.unpack(gentest_common_cxxflags), {force = true})
        add_files("include/gentest/gentest.cppm", {public = true})
        add_files("include/gentest/gentest.mock.cppm", {public = true})
        add_files("include/gentest/gentest.assertions.cppm", {public = true})
        add_files("include/gentest/gentest.bench_util.cppm", {public = true})
        add_deps("gentest_runtime", {public = true})
end

target("gentest_main")
    set_kind("static")
    gentest_apply_windows_llvm_toolchain()
    add_packages("fmt")
    add_files("src/gentest_main.cpp")
    add_includedirs(incdirs)
    add_defines(gentest_common_defines)
    add_cxxflags(table.unpack(gentest_common_cxxflags), {force = true})
    add_deps("gentest_runtime", {public = true})

local function gentest_suite(name)
    target("gentest_" .. name .. "_xmake")
        set_kind("binary")
        gentest_apply_windows_llvm_toolchain()
        gentest_attach_codegen({
            name = "gentest_" .. name .. "_xmake",
            source = path.join("tests", name, "cases.cpp"),
            headerfiles = {path.join("tests", name, "cases.hpp")},
            output_dir = path.join(current_gen_root(), name),
            deps = {"gentest_main"},
        })
end

gentest_suite("unit")
gentest_suite("integration")
gentest_suite("fixtures")
gentest_suite("skiponly")

if is_plat("linux", "macosx", "windows", "mingw") then
    target("gentest_team_smoke")
        set_kind("binary")
        gentest_apply_windows_llvm_toolchain()
        add_deps("gentest_runtime")
        add_packages("fmt")
        add_includedirs("include")
        add_files("tests/team/standalone.cpp")
end

target("gentest_death_probe")
    set_kind("binary")
    set_default(false)
    gentest_apply_windows_llvm_toolchain()
    add_deps("gentest_runtime")
    add_packages("fmt")
    add_includedirs("include")
    add_files("tests/death_supervisor/probe.cpp")

gentest_add_death_test({
    name = "gentest_death",
    suite = "gentest_death_probe",
    case = "probe/death",
    expect = "fatal diagnostic",
})

target("gentest_consumer_header_mocks_xmake")
    set_kind("static")
    gentest_apply_windows_llvm_toolchain()
    gentest_add_mocks({
        name = "gentest_consumer_header_mocks_xmake",
        defs = {"tests/consumer/header_mock_defs.hpp", "tests/consumer/additional_header_mock_defs.hpp"},
        headerfiles = {
            "tests/consumer/header_mock_defs.hpp",
            "tests/consumer/additional_header_mock_defs.hpp",
            "tests/consumer/service.hpp",
            "tests/consumer/additional_service.hpp",
        },
        header_name = "gentest_consumer_mocks.hpp",
        output_dir = path.join(current_gen_root(), "consumer_header_mocks"),
        deps = {"gentest_runtime"},
        target_id = "consumer_header_mocks",
        defines = {"GENTEST_XMAKE_HEADER_MOCKS_DEFINE=1"},
        clang_args = {"-DGENTEST_XMAKE_HEADER_MOCKS_CODEGEN=1"},
    })

target("gentest_consumer_header_xmake")
    set_kind("binary")
    gentest_apply_windows_llvm_toolchain()
    gentest_attach_codegen({
        name = "gentest_consumer_header_xmake",
        source = "tests/consumer/cases.cpp",
        headerfiles = {"tests/consumer/cases.hpp"},
        main = "tests/consumer/main.cpp",
        output_dir = path.join(current_gen_root(), "consumer_header"),
        deps = {"gentest_main", "gentest_consumer_header_mocks_xmake"},
        defines = {"GENTEST_XMAKE_HEADER_CONSUMER_DEFINE=1"},
        clang_args = {"-DGENTEST_XMAKE_HEADER_CONSUMER_CODEGEN=1"},
    })

target("gentest_consumer_header_only_xmake")
    set_kind("binary")
    gentest_apply_windows_llvm_toolchain()
    gentest_attach_codegen({
        name = "gentest_consumer_header_only_xmake",
        headerfiles = {"tests/consumer/header_only_cases.hpp"},
        output_dir = path.join(current_gen_root(), "consumer_header_only"),
        deps = {"gentest_main"},
    })

if enable_module_targets then
    target("gentest_consumer_module_mocks_xmake")
        set_kind("static")
        gentest_apply_windows_llvm_toolchain()
        gentest_add_mocks({
            name = "gentest_consumer_module_mocks_xmake",
            kind = "modules",
            defs = {"tests/consumer/service_module.cppm", "tests/consumer/module_mock_defs.cppm"},
            defs_modules = {"gentest.consumer_service", "gentest.consumer_mock_defs"},
            headerfiles = {"tests/consumer/service_module.cppm", "tests/consumer/module_mock_defs.cppm"},
            module_name = "gentest.consumer_mocks",
            output_dir = path.join(current_gen_root(), "consumer_module_mocks"),
            deps = {"gentest"},
            target_id = "consumer_module_mocks",
            defines = {"GENTEST_XMAKE_MODULE_MOCKS_DEFINE=1"},
            clang_args = {"-DGENTEST_XMAKE_MODULE_MOCKS_CODEGEN=1"},
        })

    target("gentest_consumer_module_xmake")
        set_kind("binary")
        gentest_apply_windows_llvm_toolchain()
        gentest_attach_codegen({
            name = "gentest_consumer_module_xmake",
            kind = "modules",
            module_name = "gentest.consumer_cases",
            source = "tests/consumer/cases.cppm",
            main = "tests/consumer/main.cpp",
            output_dir = path.join(current_gen_root(), "consumer_module"),
            deps = {"gentest_main", "gentest", "gentest_consumer_module_mocks_xmake"},
            defines = {"GENTEST_CONSUMER_USE_MODULES=1", "GENTEST_XMAKE_MODULE_CONSUMER_DEFINE=1"},
            clang_args = {"-DGENTEST_XMAKE_MODULE_CONSUMER_CODEGEN=1"},
        })
end

target("poc_cross_aarch64_qemu")
    set_kind("phony")
    on_run(function ()
        -- Use a plain shell call; this target is marked local/manual in other build systems too.
        os.vrunv("bash", {path.join(project_root, "scripts", "poc_cross_aarch64_qemu.sh")})
    end)

target("poc_cross_riscv64_qemu")
    set_kind("phony")
    on_run(function ()
        -- Use a plain shell call; this target is marked local/manual in other build systems too.
        os.vrunv("bash", {path.join(project_root, "scripts", "poc_cross_riscv64_qemu.sh")})
    end)
