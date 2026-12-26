#!/usr/bin/env python3
"""Check the complete hosted compiler compatibility inventory."""

import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
from ci_matrix import MATRIX_FILE, select_matrix
from llvm_tools import LLVM_MAJOR, POLICY


class MatrixTests(unittest.TestCase):
    def test_full_selection_preserves_every_catalog_entry(self):
        catalog = json.loads(MATRIX_FILE.read_text(encoding="utf-8"))
        selected = select_matrix()
        self.assertEqual(set(selected), {"linux", "windows", "macos"})
        for host, entries in catalog.items():
            with self.subTest(host=host):
                self.assertTrue(entries)
                if host == "windows":
                    for compiler in ("clang", "msvc"):
                        actual = [{key: value for key, value in entry.items() if key != "compiler"}
                                  for entry in selected[host]["include"] if entry["compiler"] == compiler]
                        self.assertEqual(actual, entries)
                    self.assertEqual(len(selected[host]["include"]), 2 * len(entries))
                else:
                    self.assertEqual(selected[host]["include"], entries)
                self.assertFalse(any("routine" in entry for entry in entries))
        self.assertTrue(any(job.get("enable_package_tests") == "ON" for job in selected["windows"]["include"]))
        self.assertTrue(any(job["compiler"] == "appleclang" for job in selected["macos"]["include"]))

    def test_primary_and_sanitizer_lanes_are_present(self):
        linux = select_matrix()["linux"]["include"]
        primary = [entry for entry in linux if entry.get("primary") and entry["compiler"] == "clang"]
        self.assertEqual({entry["build_type"] for entry in primary}, {"debug", "ASan+UBSan", "TSan"})
        self.assertTrue(all(entry["clang_version"] == str(LLVM_MAJOR) for entry in primary))
        primary_debug = next(entry for entry in primary if entry["build_type"] == "debug")
        self.assertEqual(primary_debug["enable_package_tests"], "ON")
        # Allure tests run in every lane now that the writer needs no optional library.
        self.assertFalse(any("allure" in entry for entry in linux))
        self.assertEqual(next(entry for entry in primary if entry["build_type"] == "ASan+UBSan")["preset"], "alusan-system")
        self.assertEqual(next(entry for entry in primary if entry["build_type"] == "TSan")["preset"], "tsan-system")

    def test_older_compiler_compatibility_and_known_leak_gap_remain_explicit(self):
        selected = select_matrix()
        self.assertTrue({"19", "20", "21", "22"}.issubset(
            {entry.get("clang_version") or entry.get("llvm_version") for entry in selected["linux"]["include"]}))
        self.assertTrue({"21.1.4", "22.1.0", POLICY["release"]}.issubset(
            {entry["llvm-version"] for entry in selected["windows"]["include"]}))
        self.assertTrue({"llvm@20", "llvm@21", f"llvm@{LLVM_MAJOR}"}.issubset(
            {entry["compiler"] for entry in selected["macos"]["include"]}))
        linux = selected["linux"]["include"]
        self.assertFalse(any(entry.get("clang_version") == "20" and entry.get("preset") == "alusan-system" for entry in linux))
        self.assertTrue(any(entry.get("clang_version") == "20" and entry.get("preset") == "tsan-system" for entry in linux))

    def test_windows_effective_configs_are_unique_and_keep_msvc(self):
        windows = select_matrix()["windows"]["include"]
        self.assertEqual(len({(entry["llvm-version"], entry["variant"], entry["compiler"]) for entry in windows}), len(windows))
        self.assertTrue(all(entry["preset"] == "debug-system" for entry in windows))
        catalog = json.loads(MATRIX_FILE.read_text(encoding="utf-8"))["windows"]
        expected = {(entry["llvm-version"], entry["variant"], compiler)
                    for entry in catalog for compiler in ("clang", "msvc")}
        self.assertTrue(expected)
        self.assertEqual({(entry["llvm-version"], entry["variant"], entry["compiler"]) for entry in windows}, expected)

        workflow = (ROOT / ".github/workflows/cmake.yml").read_text()
        windows_workflow = workflow.split("\n  windows:\n", 1)[1].split("\n  linux:\n", 1)[0]
        steps = {step.splitlines()[0]: step for step in windows_workflow.split("      - name: ")[1:]}
        for name in ("Configure", "Build", "Test Bazel helper contract", "Test"):
            self.assertIn("if: matrix.compiler == 'clang'", steps[name])
            self.assertIn("RelWithDebInfo", steps[name])
        self.assertIn("if: matrix.compiler == 'msvc'", steps["Configure/Build/Test (MSVC)"])
        self.assertIn("ctest @ctestArgs", steps["Configure/Build/Test (MSVC)"])
        self.assertIn("RelWithDebInfo", steps["Configure/Build/Test (MSVC)"])
        self.assertIn("matrix.compiler", windows_workflow.split("    runs-on:", 1)[0])
        with tempfile.TemporaryDirectory() as temp:
            catalog = json.loads(MATRIX_FILE.read_text(encoding="utf-8"))
            catalog["windows"].append({**catalog["windows"][0], "preset": "release-system"})
            source = Path(temp) / "matrix.json"
            source.write_text(json.dumps(catalog))
            with self.assertRaisesRegex(ValueError, "Duplicate effective Windows"):
                select_matrix(source)

    def test_workflow_actions_do_not_require_node20(self):
        workflows = {path.name: path.read_text(encoding="utf-8")
                     for path in (ROOT / ".github/workflows").glob("*.yml")}
        combined = "\n".join(workflows.values())
        self.assertNotIn("ilammy/msvc-dev-cmd@", combined)
        self.assertNotIn("actions/upload-artifact@v4", combined)
        self.assertIn("actions/upload-artifact@v6", workflows["clang_leaks.yml"])
        self.assertIn("actions/upload-artifact@v6", workflows["recording.yml"])

        windows = workflows["cmake.yml"].split("\n  windows:\n", 1)[1].split("\n  linux:\n", 1)[0]
        self.assertIn("Microsoft.VisualStudio.Component.VC.Tools.x86.x64", windows)
        self.assertIn('VsDevCmd.bat"', windows)
        self.assertIn("-arch=amd64 -host_arch=amd64", windows)
        self.assertIn("$env:GITHUB_ENV", windows)

    def test_old_host_tooling_must_be_an_explicit_compatibility_lane(self):
        with tempfile.TemporaryDirectory() as temp:
            catalog = json.loads(MATRIX_FILE.read_text(encoding="utf-8"))
            older = next(entry for entry in catalog["linux"] if entry["host_llvm_major"] != LLVM_MAJOR)
            older.pop("compatibility")
            source = Path(temp) / "matrix.json"
            source.write_text(json.dumps(catalog))
            with self.assertRaisesRegex(ValueError, "explicit compatibility lane"):
                select_matrix(source)

    def test_primary_lanes_reject_an_old_toolchain(self):
        for platform, field, wrong in (("linux", "clang_version", "21"),
                                       ("windows", "llvm-version", "22.1.0"),
                                       ("macos", "compiler", "llvm@21")):
            with self.subTest(platform=platform), tempfile.TemporaryDirectory() as temp:
                catalog = json.loads(MATRIX_FILE.read_text(encoding="utf-8"))
                primary = next(entry for entry in catalog[platform] if entry.get("primary"))
                primary[field] = wrong
                source = Path(temp) / "matrix.json"
                source.write_text(json.dumps(catalog))
                with self.assertRaisesRegex(ValueError, f"must use LLVM {LLVM_MAJOR}"):
                    select_matrix(source)

    def test_empty_or_obsolete_catalog_fails(self):
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / "matrix.json"
            source.write_text(json.dumps({"linux": [], "windows": [], "macos": []}))
            with self.assertRaisesRegex(ValueError, "Empty"):
                select_matrix(source)
            catalog = json.loads(MATRIX_FILE.read_text(encoding="utf-8"))
            catalog["linux"][0]["routine"] = True
            source.write_text(json.dumps(catalog))
            with self.assertRaisesRegex(ValueError, "Routine CI profiles"):
                select_matrix(source)

    def test_diagnostic_policy_uses_lane_fields_instead_of_display_names(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            for name in ("CMakePresets.json", ".github/workflows/cmake.yml", ".github/workflows/coverage.yml",
                         ".github/workflows/clang_leaks.yml"):
                destination = root / name
                destination.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(ROOT / name, destination)
            (root / "scripts").mkdir()
            matrix = json.loads(MATRIX_FILE.read_text(encoding="utf-8"))
            for row in matrix["linux"]:
                row["name"] = "A freely editable display name"

            def check():
                (root / "scripts/ci_matrix.json").write_text(json.dumps(matrix))
                return subprocess.run(["cmake", f"-DSOURCE_DIR={root}", "-P",
                                       str(ROOT / "tests/cmake/scripts/CheckDiagnosticWorkflowLanes.cmake")],
                                      capture_output=True, text=True)

            result = check()
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            for selector, field in (("ASan+UBSan", "ctest_parallel"), ("apk", "codegen_jobs")):
                row = next(row for row in matrix["linux"] if selector in (row["build_type"], row["pkg_manager"]))
                original = row[field]
                row[field] = 1
                result = check()
                self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn(field, result.stderr)
                row[field] = original

    def test_cli_outputs_full_inventory_and_rejects_removed_profile_option(self):
        with tempfile.TemporaryDirectory() as temp:
            output = Path(temp) / "outputs"
            result = subprocess.run([sys.executable, str(ROOT / "scripts/ci_matrix.py"),
                                     "--github-output", str(output)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            parsed = {key: json.loads(value) for key, value in (line.split("=", 1) for line in output.read_text().splitlines())}
            self.assertEqual(parsed, select_matrix())
            bad = subprocess.run([sys.executable, str(ROOT / "scripts/ci_matrix.py"), "--profile", "pr"],
                                 capture_output=True, text=True)
            self.assertNotEqual(bad.returncode, 0)
            self.assertEqual(bad.stdout, "")

    def test_every_ctest_invocation_fails_when_it_selects_no_tests(self):
        # A renamed or unregistered test must not turn a `ctest -R` gate green.
        for name in ("cmake.yml", "coverage.yml"):
            workflow = (ROOT / ".github/workflows" / name).read_text(encoding="utf-8")
            invocations = []
            for line in workflow.splitlines():
                stripped = line.strip().removeprefix("run: ")
                if stripped.startswith(("ctest ", "ctest_args=(", "$ctestArgs = @(")):
                    invocations.append(stripped)
            self.assertTrue(invocations, name)
            for invocation in invocations:
                # `ctest "${ctest_args[@]}"` and `ctest @ctestArgs` only expand an array checked above.
                if invocation in ('ctest "${ctest_args[@]}"', "ctest @ctestArgs"):
                    continue
                with self.subTest(workflow=name, invocation=invocation):
                    self.assertIn("--no-tests=error", invocation)


if __name__ == "__main__":
    unittest.main()
