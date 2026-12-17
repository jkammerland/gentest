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
            for layout in (*suite.LAYOUTS, "modules-shared"):
                src = Path(work) / layout
                suite.generate(src, layout, 2)
                for name in ("orders000", "orders001"):
                    suffix = ".hpp" if layout == "headers" else ".cppm"
                    declaration = (src / (name + suffix)).read_text()
                    body = (src / (name + ".cpp")).read_text()
                    self.assertIn("void subtotal(int quantity);", declaration)
                    self.assertIn("co_await gentest::async::yield()", body)
                    self.assertEqual("import std;" in body, layout in ("modules-std", "modules-shared"))
                    self.assertEqual("#include <vector>" in body, layout not in ("modules-std", "modules-shared"))
                    self.assertEqual("import gentest;" in declaration, layout != "headers")
                    if layout in ("modules-std", "modules-shared"):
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
        shared = edge("CMakeFiles/registration.cppm.o", "CMakeFiles/gentest_registration.pcm")
        self.assertEqual(suite.account([*native, shared], "modules-shared", "clean", 1)["interfaces"], 2)
        for invalid in (native, [*native, shared, shared], [*native, edge("registration.cppm.o")]):
            with self.assertRaisesRegex(RuntimeError, "Missing shared registration module"):
                suite.account(invalid, "modules-shared", "clean", 1)
        for layout, invalid in (("modules-std", actions), ("modules", native)):
            with self.assertRaisesRegex(RuntimeError, "module dependencies"):
                suite.account(invalid, layout, "clean", 1)

    def test_every_generated_source_imports_the_selected_provider(self):
        with tempfile.TemporaryDirectory() as work:
            build = Path(work)
            generated = build / "gentest/suite"
            generated.mkdir(parents=True)
            with self.assertRaises(RuntimeError):
                suite.verify_registration_imports(build, 1, True)
            (generated / "tu_0000.registration.gentest.cpp").write_text("import gentest_registration;\n")
            suite.verify_registration_imports(build, 1, True)
            (generated / "tu_0001.registration.gentest.cpp").write_text("import orders001;\n")
            for shared in (False, True):
                with self.assertRaises(RuntimeError):
                    suite.verify_registration_imports(build, 2, shared)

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
