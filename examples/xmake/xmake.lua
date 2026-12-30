set_project("shop")
set_languages("cxx20")
add_rules("mode.debug", "mode.release")

local gentest = os.getenv("GENTEST_PREFIX") or "/opt/gentest"

-- The helper links the fmt of the gentest installation if it has one.
if #os.files(path.join(gentest, "lib*", "*fmt*")) == 0 then
    add_requires("fmt")
end

includes(path.join(gentest, "share", "gentest", "xmake", "gentest.lua"))

gentest_configure({
    project_root = os.projectdir(),
    gentest_root = gentest,
    incdirs = {"tests"},
    gentest_common_defines = {},
    gentest_common_cxxflags = {"-Wno-attributes"},
    codegen = {
        exe = path.join(gentest, "bin", is_host("windows") and "gentest_codegen.exe" or "gentest_codegen"),
    },
})

target("shop_mocks")
    set_kind("static")
    gentest_add_mocks({
        name = "shop_mocks",
        defs = {"tests/mocks.hpp"},
        header_name = "shop_mocks.hpp",
        output_dir = "build/gentest/shop_mocks",
    })

target("hello_tests")
    set_kind("binary")
    gentest_attach_codegen({
        name = "hello_tests",
        headerfiles = {"tests/hello.hpp"},
        main = "tests/main.cpp",
        output_dir = "build/gentest/hello_tests",
    })
    add_tests("default")

target("checkout_tests")
    set_kind("binary")
    gentest_attach_codegen({
        name = "checkout_tests",
        headerfiles = {"tests/checkout.hpp"},
        main = "tests/main.cpp",
        output_dir = "build/gentest/checkout_tests",
        deps = {"shop_mocks"},
    })
    add_tests("default")
