#!/usr/bin/env python3
"""Protect benchmark inventory, Ninja accounting, and failure integrity."""

import os
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
import bench_developer_cycle as benchmark
import bench_module_registration as modules


class DeveloperCycleBenchmarkTests(unittest.TestCase):
    def test_installed_build_only_targets_the_consumer(self):
        self.assertEqual(benchmark.clean_build_phases(False), [("consumer_build", "cycle_tests")])

    def test_source_build_isolates_framework_work_before_consumer(self):
        self.assertEqual(benchmark.clean_build_phases(True), [
            ("host_codegen_build", "gentest_codegen"),
            ("runtime_build", "gentest_main"),
            ("supervisor_build", "gentest_supervise"),
            ("consumer_build", "cycle_tests"),
        ])

    def test_supervisor_is_separate_from_consumer_objects_and_links(self):
        for output in ("gentest/tools/supervise/CMakeFiles/gentest_supervise.dir/main.cpp.o",
                       "gentest/tools/gentest_supervise"):
            self.assertEqual(benchmark.action_category([output]), "supervisor_construction")

    def test_ninja_multi_output_edges_are_counted_once(self):
        actions = benchmark.ninja_actions([
            "# ninja log v5",
            "0\t200\t0\tgenerated_mock_registry.hpp\taaaa",
            "0\t200\t0\tgenerated_mock_impl.hpp\taaaa",
            "0\t200\t0\tgentest/src/runner.cpp.o\tbbbb",
        ])
        self.assertEqual(len(actions), 2)
        summary = benchmark.action_summary(actions)
        self.assertEqual(summary["mock_generation"], {"actions": 1, "action_seconds": 0.2})
        self.assertEqual(summary["runtime_construction"], {"actions": 1, "action_seconds": 0.2})

    def test_module_build_counts_overlapping_and_multi_output_actions(self):
        actions = benchmark.ninja_actions([
            "0\t70\t0\tsuite.mock_manifest.json\taaaa",
            "70\t220\t0\ttu_0000.registration.gentest.cpp\tbbbb",
            "70\t220\t0\ttu_0001.registration.gentest.cpp\tbbbb",
            "220\t320\t0\tpublic.bmi\tcccc",
            "320\t370\t0\ttarget/provider.cppm.o\tdddd",
            "320\t370\t0\tprovider.pcm\tdddd",
            "370\t430\t0\ttarget/consumer.cppm.o\teeee",
            "370\t450\t0\ttarget/tu_0000.registration.gentest.cpp.o\tffff",
        ])
        self.assertEqual(modules.phase_seconds("clean", actions), (0.07, 0.15, 0.29))

        combined = dict(actions[1], outputs=[*actions[0]["outputs"], *actions[1]["outputs"]])
        self.assertEqual(modules.phase_seconds("clean", [combined, *actions[2:]]), (0, 0.15, 0.29))

        with self.assertRaisesRegex(RuntimeError, "Missing mock inspection"):
            modules.phase_seconds("clean", actions[1:])

        # Two aliases of a single registration cannot stand in for two modules.
        one_source = dict(actions[1], outputs=[
            "tu_0000.registration.gentest.cpp",
            "/build/tu_0000.registration.gentest.cpp",
        ])
        with self.assertRaisesRegex(RuntimeError, "Expected two module registrations"):
            modules.phase_seconds("clean", [actions[0], one_source, *actions[2:]])

        self.assertEqual(modules.phase_seconds("unchanged", []), (0, 0, 0))
        with self.assertRaisesRegex(RuntimeError, "Unexpected work"):
            modules.phase_seconds("unchanged", actions)
        with self.assertRaisesRegex(RuntimeError, "missed consumer"):
            modules.phase_seconds("consumer", actions[:4])

    def test_implementation_edit_only_recompiles_one_object_and_links(self):
        actions = benchmark.ninja_actions([
            "0\t10\t0\ttarget/cases_impl.cpp.o.ddi\taaaa",
            "10\t80\t0\ttarget/cases_impl.cpp.o\tbbbb",
            f"80\t100\t0\t{modules.TARGET}\tcccc",
        ])
        self.assertEqual(modules.phase_seconds("implementation", actions), (0, 0, 0.07))
        modules.verify_module_build("implementation", "", True, actions)

        for extra in ("provider.cppm.o", "consumer.pcm", "gentest.bmi", "tu.registration.gentest.cpp.o"):
            with self.subTest(extra=extra), self.assertRaisesRegex(RuntimeError, "implementation compilation"):
                modules.phase_seconds("implementation", [*actions, {"outputs": [extra]}])
        for missing in (1, 2):
            with self.assertRaisesRegex(RuntimeError, "relink"):
                modules.phase_seconds("implementation", actions[:missing] + actions[missing + 1:])
        for output in ("suite.mock_manifest.json", "tu.registration.gentest.cpp"):
            with self.assertRaisesRegex(RuntimeError, "Unexpected module scan"):
                modules.verify_module_build("implementation", "", False, [{"outputs": [output]}])

    def test_module_benchmark_requires_actual_reuse_on_edits(self):
        hit = "gentest_codegen: reused precompiled module 'gentest'"
        miss = "gentest_codegen: module precompile command for 'gentest':"
        split = [{"outputs": ["test.mock_manifest.json"]}, {"outputs": ["test.registration.gentest.cpp"]}]
        combined = [{"outputs": [*split[0]["outputs"], *split[1]["outputs"]]}]
        modules.verify_module_build("clean", miss + miss, False, split)
        modules.verify_module_build("clean", miss, True, combined)
        modules.verify_module_build("provider", hit, True, combined)
        modules.verify_module_build("consumer", miss, False, combined)
        with self.assertRaisesRegex(RuntimeError, "expected reuse=False"):
            modules.verify_module_build("clean", miss, False, split)
        for log in ("", miss, hit + miss, hit + hit):
            with self.assertRaisesRegex(RuntimeError, "expected reuse=True"):
                modules.verify_module_build("consumer", log, True, combined)

    def test_inventory_rejects_vacuous_missing_extra_and_duplicate_cases(self):
        expected = {"suite/a", "suite/b"}
        benchmark.validate_inventory(["suite/b", "suite/a"], ["suite/a", "suite/b"], expected)
        for runner, ctest in (
            ([], []),
            (["suite/a"], ["suite/a", "suite/b"]),
            (["suite/a", "suite/b"], ["suite/a"]),
            (["suite/a", "suite/b", "suite/c"], ["suite/a", "suite/b"]),
            (["suite/a", "suite/a"], ["suite/a", "suite/b"]),
            (["suite/a", "suite/b"], ["suite/a", "suite/b", "suite/b"]),
        ):
            with self.subTest(runner=runner, ctest=ctest), self.assertRaises(ValueError):
                benchmark.validate_inventory(runner, ctest, expected)
        with self.assertRaises(ValueError):
            benchmark.validate_inventory([], [], set())

    def test_registration_outputs_are_not_mistaken_for_mock_generation(self):
        self.assertEqual(benchmark.action_category([
            "gentest/cycle_tests/tu_0000_cases.header_registration.gentest.cpp",
            "gentest/cycle_tests/cycle_tests_mock_registry.hpp",
            "gentest/cycle_tests/cycle_tests_mock_impl.hpp",
        ]), "registration_generation")
        self.assertEqual(benchmark.action_category([
            "generated/mocks/tu_0000_defs.header_registration.gentest.cpp",
            "generated/mocks/cycle_mocks_mock_registry.hpp",
        ]), "mock_generation")

    def test_cmake_regeneration_is_not_runtime_construction(self):
        actions = benchmark.ninja_actions([
            "1\t241\t0\tbuild.ninja\taaaa",
            "1\t241\t0\t/build/gentest/src/cmake_install.cmake\taaaa",
            "1\t241\t0\t/build/gentest/src/CTestTestfile.cmake\taaaa",
        ])
        self.assertEqual(benchmark.action_summary(actions), {
            "cmake_regeneration": {"actions": 1, "action_seconds": 0.24},
        })

    def test_compacted_log_does_not_recount_old_actions(self):
        old = "0\t200\t1\tcases.cpp.o\taaaa"
        retained = "0\t300\t2\tfixtures.cpp.o\tbbbb"
        rebuilt = "10\t400\t3\tcases.cpp.o\tcccc"
        linked = "400\t450\t4\tcycle_tests\tdddd"
        before = ["# ninja log v5", old, retained, old]
        after = ["# ninja log v5", retained, rebuilt, linked]
        self.assertEqual(benchmark.new_ninja_lines(before, after), [rebuilt, linked])
        self.assertEqual(len(benchmark.ninja_actions(benchmark.new_ninja_lines(before, after))), 2)

    def test_edit_anchor_failures_preserve_the_workload(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "cases.cpp"
            for contents in ("unrelated source", "anchor anchor"):
                path.write_text(contents)
                with self.assertRaises(ValueError):
                    benchmark.replace_once(path, "anchor", "changed")
                self.assertEqual(path.read_text(), contents)

    def test_failed_commands_keep_exit_status_and_diagnostics(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            record = {"sample": 1, "scenario": "cold", "phases": []}
            log = root / "failure.log"
            with self.assertRaisesRegex(RuntimeError, "exited 7"):
                benchmark.timed(
                    [sys.executable, "-c", "print('deliberate build failure'); raise SystemExit(7)"],
                    root, dict(os.environ), log, record, "consumer_build",
                )
            self.assertEqual(record["phases"][0]["returncode"], 7)
            self.assertIn("deliberate build failure", log.read_text())
            self.assertGreaterEqual(record["phases"][0]["seconds"], 0)


if __name__ == "__main__":
    unittest.main()
