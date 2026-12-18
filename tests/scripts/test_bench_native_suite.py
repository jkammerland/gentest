"""Contracts for the native suite, independent of the installed C++ toolchain."""

from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
import bench_native_suite as suite


def edge(*outputs):
    return {"start_ms": 10, "end_ms": 110, "outputs": outputs}


class NativeSuiteTests(unittest.TestCase):
    def test_only_the_preludes_differ(self):
        with tempfile.TemporaryDirectory() as work:
            for layout in suite.LAYOUTS:
                src = Path(work) / layout
                suite.generate(src, layout, 2)
                for name in ("orders000", "orders001"):
                    suffix = ".hpp" if layout == "headers" else ".cppm"
                    declaration = (src / (name + suffix)).read_text()
                    body = (src / (name + ".cpp")).read_text()
                    self.assertIn("void subtotal(int quantity);", declaration)
                    self.assertIn("co_await gentest::async::yield()", body)
                    self.assertEqual("import std;" in body, layout == "modules-std")
                    self.assertEqual("#include <vector>" in body, layout != "modules-std")
                    self.assertEqual("import gentest;" in declaration, layout != "headers")
                    if layout == "modules-std":
                        self.assertNotIn("#include", body + declaration)

                    marker = f"namespace {name} {{"
                    for source, ext in ((declaration, ".hpp"), (body, ".cpp")):
                        header = (Path(work) / "headers" / (name + ext)).read_text()
                        self.assertEqual(source.split(marker)[1], header.split(marker)[1])

    def test_clean_build_requires_standard_module_for_native_layout_only(self):
        actions = [
            edge("suite"), edge("orders000.cpp.o"), edge("orders000.cppm.o", "orders000.pcm"),
            edge("tu.registration.gentest.cpp", "suite.mock_manifest.json"), edge("tu.registration.gentest.cpp.o"),
            edge("gentest.bmi"), edge("bench_util.bmi"),
        ]
        native = [*actions, edge("CMakeFiles/@cmake_cxx_std@synth_0.dir/123.bmi")]
        stats = suite.account(native, "modules-std", "clean", 1)
        self.assertEqual(stats["codegen_s"], 0.1)
        self.assertEqual(stats["object_s"], 0.3)
        self.assertEqual(stats["imported_bmis"], 3)
        for layout, invalid in (("modules-std", actions), ("modules", native)):
            with self.assertRaisesRegex(RuntimeError, "module dependencies"):
                suite.account(invalid, layout, "clean", 1)

    def test_registration_module_matches_ninja_plan_in_both_module_layouts(self):
        with tempfile.TemporaryDirectory() as work:
            build = Path(work)
            plan = build / "build.ninja"
            plan.write_text("build orders000.cppm.o: compile orders000.cppm\n")
            self.assertEqual(suite.registration_plan(build, {}), "headers")
            plan.write_text("build CMakeFiles/suite.dir/registration.cppm.o: compile registration.cppm\n")
            self.assertEqual(suite.registration_plan(build, {}), "private")
            settings = {}
            plan.write_text("build CMakeFiles/gentest__registration@synth_0.dir/reg.bmi: compile registration.cppm\n")
            self.assertEqual(suite.registration_plan(build, settings), "installed")
            self.assertEqual(settings, {"registration_module": "installed", "private_registration_module": False})
            plan.write_text("build orders000.cppm.o: compile orders000.cppm\n")
            with self.assertRaisesRegex(RuntimeError, "strategy changed"):
                suite.registration_plan(build, settings)

        module = edge("CMakeFiles/registration.cppm.o", "CMakeFiles/gentest_registration.pcm")
        for layout in ("modules", "modules-std"):
            actions = [edge("suite"), edge("orders000.cpp.o"), edge("orders000.cppm.o", "orders000.pcm"),
                       edge("tu.registration.gentest.cpp"), edge("tu.registration.gentest.cpp.o")]
            if layout == "modules-std":
                actions.append(edge("CMakeFiles/@cmake_cxx_std@synth_0.dir/123.bmi"))

            stats = suite.account([*actions, module], layout, "clean", 1, mode="private")
            self.assertEqual(stats["interfaces"], 2)
            for invalid in (actions, [*actions, module, module], [*actions, edge("registration.cppm.o")]):
                with self.assertRaisesRegex(RuntimeError, "Unexpected registration module"):
                    suite.account(invalid, layout, "clean", 1, mode="private")
            with self.assertRaisesRegex(RuntimeError, "Unexpected registration module"):
                suite.account([*actions, module], layout, "declaration", 1, mode="private")

            installed = edge("CMakeFiles/gentest__registration@synth_0.dir/reg.bmi")
            stats = suite.account([*actions, installed], layout, "clean", 1, mode="installed")
            self.assertEqual(stats["interfaces"], 1)
            self.assertEqual(stats["imported_bmis"], 1 + int(layout == "modules-std"))
            for extra in ([], [installed, installed], [installed, module]):
                with self.assertRaisesRegex(RuntimeError, "Unexpected registration module"):
                    suite.account(actions + extra, layout, "clean", 1, mode="installed")
            with self.assertRaisesRegex(RuntimeError, "Unexpected registration module"):
                suite.account([*actions, installed], layout, "declaration", 1, mode="installed")

    def test_every_generated_source_imports_the_planned_module(self):
        with tempfile.TemporaryDirectory() as work:
            build = Path(work)
            generated = build / "gentest/suite"
            generated.mkdir(parents=True)
            with self.assertRaises(RuntimeError):
                suite.verify_registration_imports(build, 1, "private")
            (generated / "tu_0000.registration.gentest.cpp").write_text("import gentest_registration;\n")
            suite.verify_registration_imports(build, 1, "private")
            suite.verify_registration_imports(build, 1, "installed")
            (generated / "tu_0001.registration.gentest.cpp").write_text("import orders001;\n")
            for mode in ("headers", "private", "installed"):
                with self.assertRaises(RuntimeError):
                    suite.verify_registration_imports(build, 2, mode)

    def test_reuse_requires_the_provider_and_every_unchanged_interface(self):
        provider = "reused precompiled module 'gentest'\n"
        hit = "discovery hit for 'orders001.cppm'\n"
        self.assertEqual(suite.verify_reuse(provider + hit, "declaration", 2), 1)
        for log in (provider, hit, provider + hit + hit, provider + hit.replace("001", "000")):
            with self.assertRaisesRegex(RuntimeError, "discovery hits"):
                suite.verify_reuse(log, "declaration", 2)
        with self.assertRaisesRegex(RuntimeError, "discovery hits"):
            suite.verify_reuse(hit, "clean", 2)

    def test_body_edits_have_no_hidden_rebuilds(self):
        actions = [edge("suite"), edge("orders000.cpp.o"), edge("orders000.cpp.o.ddi")]
        suite.account(actions, "modules-std", "body", 2)
        for extra in ("gentest.bmi", "orders000.pcm", "orders001.cpp.o", "tu.registration.gentest.cpp"):
            with self.subTest(extra=extra), self.assertRaisesRegex(RuntimeError, "Unexpected work"):
                suite.account([*actions, edge(extra)], "modules-std", "body", 2)
        with self.assertRaisesRegex(RuntimeError, "Missing test bodies"):
            suite.account(actions, "modules-std", "all-bodies", 2)
        with self.assertRaisesRegex(RuntimeError, "missing link"):
            suite.account(actions[1:], "modules-std", "body", 2)

    def test_execution_requires_all_parameters_and_metadata(self):
        names = ["average", "bounds", "catalog", "lookup", "ordering", "sort", "sum", "labels",
                 "subtotal(1)", "subtotal(2)", "subtotal(3)", "subtotal(5)", "subtotal(8)", "subtotal(13)"]
        rows = [{"name": "orders000/" + name, "kind": "test", "async": False, "fixtureLifetime": "none",
                 "skipped": False} for name in names]
        rows[2]["fixtureLifetime"] = "suite"
        rows[3]["async"] = True
        rows[5]["kind"] = "bench"
        rows[6]["kind"] = "jitter"
        suite.verify_inventory(rows, 1, False)
        for invalid in ([], rows[:-1], [*rows, rows[0]], [*rows[:-1], dict(rows[-1], skipped=True)]):
            with self.assertRaisesRegex(RuntimeError, "Incorrect inventory"):
                suite.verify_inventory(invalid, 1, False)
        with self.assertRaisesRegex(RuntimeError, "Incorrect inventory"):
            suite.verify_inventory(rows, 1, True)
        rows[7]["name"] = "orders000/renamed"
        suite.verify_inventory(rows, 1, True)


if __name__ == "__main__":
    unittest.main()
