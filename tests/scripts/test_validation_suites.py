"""Contracts for the resolved commands shared by local validation and CI."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
from validation_suites import suite_commands


class SuiteContracts(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.input_work = Path(self.temp.name)
        # macOS spells this temporary directory as /var but resolves it under /private/var.
        self.work = self.input_work.resolve()
        self.codegen = self.work / "installed-codegen"

    def commands(self, suite):
        return suite_commands(suite, ROOT, self.input_work, codegen=self.codegen, cc="selected-clang", cxx="selected-clang++")

    def test_bazel_consumers_are_built_and_executed_with_the_selected_toolchain(self):
        commands = self.commands("bazel")
        builds = [command for command in commands if len(command.args) > 2 and command.args[2] in ("build", "test")]
        self.assertEqual(len(builds), 4)
        self.assertIn("//:codegen_check_invalid", builds[0].args)
        self.assertIn("//:gentest_death", builds[0].args)
        self.assertIn("//:gentest_process_smoke", builds[0].args)
        self.assertIn("//:gentest_udp_relay_smoke", builds[0].args)
        self.assertIn("//:gentest_notifications_native_smoke", builds[0].args)
        for command in builds:
            self.assertIn("--repo_contents_cache=", command.args)
            self.assertIn("--repo_env=GENTEST_BAZEL_LOCAL_CLANG", command.args)
            self.assertEqual(command.env["GENTEST_BAZEL_LOCAL_CLANG"], "selected-clang++")
            self.assertEqual(command.env["CC"], "selected-clang")
            self.assertEqual(command.env["CXX"], "selected-clang++")
            for key in ("CC", "CXX"):
                self.assertIn("--action_env=" + key, command.args)
                self.assertIn("--host_action_env=" + key, command.args)
            for obsolete in ("GENTEST_CODEGEN_HOST_CLANG", "GENTEST_CODEGEN_RESOURCE_DIR"):
                self.assertFalse(any(arg.split("=", 1)[-1] == obsolete for arg in command.args))
        self.assertIn("--experimental_cpp_modules", builds[2].args)
        self.assertIn("//:gentest_consumer_header_bazel", builds[1].args)
        self.assertIn("//:gentest_consumer_module_bazel", builds[2].args)
        self.assert_consumers(commands, "bazel")
        self.assertEqual((builds[3].args[2], builds[3].args[-1]), ("test", "//..."))
        self.assertEqual(builds[3].cwd, ROOT / "examples/bazel")
        self.assertTrue(commands[-1].args[-1].endswith("CheckBazelBzlmodConsumer.cmake"))

    def assert_consumers(self, commands, backend):
        expected = [["--list"], ["--run=consumer/consumer/module_test", "--kind=test"],
                    ["--run=consumer/consumer/module_mock", "--kind=test"],
                    ["--run=consumer/consumer/log_sink", "--kind=test"],
                    ["--run=consumer/consumer/module_bench", "--kind=bench"],
                    ["--run=consumer/consumer/module_jitter", "--kind=jitter"]]
        for style in ("header", "module"):
            target = f"gentest_consumer_{style}_{backend}"
            prefix = [str(self.work / "bazel-bin" / target)] if backend == "bazel" else ["xmake", "r", "-y", target]
            actual = [command.args[len(prefix):] for command in commands if command.args[:len(prefix)] == prefix]
            self.assertEqual(actual, expected)

    def assert_copies_only_sources(self, name, tests, files):
        # A developer's build folder or link to the checkout must stay behind, and no source may.
        source = ROOT / "examples" / name
        self.assertEqual(tests.args[-3:], ["copy_directory", str(source / "tests"), str(self.work / "example/tests")])
        self.assertEqual(files.args[2], "copy")
        self.assertEqual(files.args[-1], str(self.work / "example"))
        needed = {str(path) for path in source.iterdir() if path.is_file() and path.name != "README.md"}
        self.assertEqual(set(files.args[3:-1]), needed)

    def test_xmake_consumers_run_through_the_configured_target_and_codegen(self):
        commands = self.commands("xmake")
        self.assertEqual(commands[0].args[:6], ["xmake", "f", "-c", "-y", "-m", "release"])
        self.assertIn(str(self.work / "build"), commands[0].args)
        self.assert_consumers(commands, "xmake")
        for command in commands:
            self.assertEqual(command.env["GENTEST_CODEGEN"], str(self.codegen))
            self.assertEqual(command.env["GENTEST_CODEGEN_HOST_CLANG"], "selected-clang++")
        for target in ("unit", "integration", "fixtures", "skiponly"):
            self.assertIn(["xmake", "r", "-y", f"gentest_{target}_xmake", "--fail-on-empty"], [c.args for c in commands])
        self.assertIn(["xmake", "test", "-y", "gentest_death/death"], [c.args for c in commands])
        for target in ("gentest_process_smoke", "gentest_udp_relay_smoke", "gentest_notifications_native_smoke"):
            self.assertIn(["xmake", "r", "-y", target], [c.args for c in commands])
        *_, header, xrepo, copy_tests, copy_files, configure, build, test = commands
        self.assertTrue(header.args[-1].endswith("CheckXmakeHeaderConsumer.cmake"))
        self.assertIn("-DREQUIRE_XMAKE=ON", header.args)
        self.assertIn("-DC_COMPILER=selected-clang", header.args)
        self.assertIn("-DGENTEST_CODEGEN_HOST_CLANG=selected-clang++", header.args)
        self.assertTrue(xrepo.args[-1].endswith("CheckXmakeXrepoConsumer.cmake"))
        self.assertIn("-DC_COMPILER=selected-clang", xrepo.args)
        self.assertIn("-DCXX_COMPILER=selected-clang++", xrepo.args)

        # The example builds against the installation that the xrepo check made.
        self.assert_copies_only_sources("xmake", copy_tests, copy_files)
        for command, action in ((configure, "f"), (build, "build"), (test, "test")):
            self.assertEqual(command.args[:4], ["xmake", action, "-P", "."])
            self.assertEqual(command.cwd, self.work / "example")
            self.assertEqual(command.env["GENTEST_PREFIX"], str(self.work / "downstream/xrepo_pkg/i"))

    def test_meson_keeps_repo_tests_and_downstream_wrap_acceptance(self):
        commands = self.commands("meson")
        self.assertEqual(len(commands), 11)
        self.assertIn("-Dcodegen_path=" + str(self.codegen), commands[0].args)
        self.assertIn("-Dcodegen_host_clang=selected-clang++", commands[0].args)
        self.assertEqual(commands[1].args[:2], ["meson", "compile"])
        self.assertEqual(commands[2].args[:2], ["meson", "test"])

        # The example builds this checkout as its subproject.
        example = self.work / "example"
        self.assert_copies_only_sources("meson", *commands[3:5])
        self.assertEqual(commands[5].args[-2:], ["make_directory", str(example / "subprojects")])
        self.assertEqual(commands[6].args[-2:], [str(ROOT), str(example / "subprojects/gentest")])
        self.assertIn("-Dgentest:codegen_path=" + str(self.codegen), commands[7].args)
        self.assertEqual(commands[9].args[:4], ["meson", "test", "-C", str(example / "build")])
        self.assertTrue(commands[10].args[-1].endswith("CheckMesonWrapConsumer.cmake"))

    def test_recording_builds_install_dependencies_before_the_example(self):
        source = self.work / "source"
        source.mkdir()
        (source / "transport.cpp").write_text("int transport() { return 42; }\n")
        (source / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.25)\n"
            "project(recording_install_contract LANGUAGES CXX)\n"
            "add_library(transport STATIC transport.cpp)\n"
            "install(TARGETS transport ARCHIVE DESTINATION lib)\n"
        )

        # A library outside the selected recording targets must still be built
        # before installation. Exercise the actual acceptance command on a clean tree.
        commands = suite_commands("recording", source, self.work, serializers=str(self.work))
        installs = [index for index, command in enumerate(commands)
                    if command.args[:2] == ["cmake", "--install"]
                    or ("--target" in command.args and "install" in command.args)]
        self.assertEqual(len(installs), 1)
        example = next(index for index, command in enumerate(commands)
                       if "-S" in command.args and str(source / "examples/08_recording") in command.args)
        self.assertLess(installs[0], example)

        configure = ["cmake", "-S", str(source), "-B", str(self.work / "build"), "-G", "Ninja",
                     f"-DCMAKE_INSTALL_PREFIX={self.work / 'install'}"]
        for args in (configure, commands[installs[0]].args):
            result = subprocess.run(args, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

        self.assertTrue(any(path.is_file() for path in (self.work / "install/lib").glob("*transport*")))


if __name__ == "__main__":
    unittest.main()
