#!/usr/bin/env python3

from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[2]
SCRIPTS = ROOT / "scripts"
sys.dont_write_bytecode = True
sys.path.insert(0, str(SCRIPTS))

import bench_case_layout_scale  # noqa: E402
import bench_case_scale  # noqa: E402
import bench_compile  # noqa: E402
import bench_frameworks  # noqa: E402
import bench_inventory  # noqa: E402
import bench_mixed_suite  # noqa: E402
import bench_module_targets  # noqa: E402
import plot_add_case  # noqa: E402
import verify_codegen_parallel  # noqa: E402


class ScaleProjectTests(unittest.TestCase):
    def test_single_tu_gentest_cases_are_header_defined(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            source_dir = Path(tmp)
            bench_case_scale.write_scale_project(source_dir, ROOT, 2, "unused", "unused")

            header = (source_dir / "gentest_cases.hpp").read_text(encoding="utf-8")
            source = (source_dir / "gentest_cases.cpp").read_text(encoding="utf-8")
            cmake = (source_dir / "CMakeLists.txt").read_text(encoding="utf-8")

            self.assertIn("#pragma once", header)
            self.assertIn("inline void case_000000()", header)
            self.assertEqual(source, '#include "gentest_cases.hpp"\n')
            self.assertIn("gentest_cases.cpp gentest_cases.hpp", cmake)

    def test_layout_limits_tuple_include_to_pinned_doctest(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            header = root / "doctest_compat.hpp"
            args = (root, ROOT, 2, "multi-tu", 2)
            bench = bench_case_layout_scale

            bench.write_scale_project(*args, bench.DEFAULT_DOCTEST_REPOSITORY, bench.DEFAULT_DOCTEST_TAG)
            self.assertIn("#include <tuple>\n#include <doctest/doctest.h>", header.read_text(encoding="utf-8"))

            bench.write_scale_project(*args, "https://github.com/doctest/doctest.git", "v2.5.3")
            self.assertEqual(header.read_text(encoding="utf-8").splitlines(), ["#pragma once", "#include <doctest/doctest.h>"])

    def test_layout_shards_are_header_defined(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            source_dir = Path(tmp)
            active = bench_case_layout_scale.write_scale_project(
                source_dir,
                ROOT,
                count=2,
                layout="multi-tu",
                shards=2,
                doctest_repository="unused",
                doctest_tag="unused",
            )

            self.assertEqual(active, 2)
            for shard in range(active):
                header_name = f"gentest_cases_{shard:03d}.hpp"
                header = (source_dir / header_name).read_text(encoding="utf-8")
                source = (source_dir / f"gentest_cases_{shard:03d}.cpp").read_text(encoding="utf-8")
                self.assertIn("gentest/test.h", header)
                self.assertIn("inline void case_", header)
                self.assertEqual(source, f'#include "{header_name}"\n')

    def test_extra_frameworks_are_opt_in_and_edit_only_the_first_shard(self) -> None:
        bench = bench_case_layout_scale
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            args = (root, ROOT, 3, "multi-tu", 2, "unused", "unused")
            bench.write_scale_project(*args)
            cmake = root / "CMakeLists.txt"
            self.assertNotIn("find_package(Catch2", cmake.read_text())
            self.assertNotIn("find_package(ut ", cmake.read_text())

            bench.write_scale_project(*args, extras=("catch2", "boost_ut"))
            for framework, check in [("catch2", "CHECK(42 == 42)"), ("boost_ut", "expect(eq(42, 42))")]:
                with self.subTest(framework=framework):
                    first = root / f"{framework}_cases_000.cpp"
                    second = root / f"{framework}_cases_001.cpp"
                    original = second.read_text()
                    self.assertIn("case/000002", original)
                    bench.edit_case(root, framework, True, "body")
                    self.assertIn(check, first.read_text())
                    self.assertNotIn("Edited", first.read_text())
                    bench.edit_case(root, framework, True, "declaration")
                    self.assertIn("case/000000Edited", first.read_text())
                    self.assertIn("case/000001", first.read_text())
                    self.assertEqual(second.read_text(), original)

    def test_extra_build_rejects_runner_rebuild_and_missing_links(self) -> None:
        check = bench_case_layout_scale.check_extra_build
        edges = {"boost_ut_tu_compile": {"count": 2}, "boost_ut_link": {"count": 1}}
        check("boost_ut", "clean", "multi-tu", 2, edges)
        with self.assertRaisesRegex(RuntimeError, "boost_ut_tu_compile"):
            check("boost_ut", "body", "multi-tu", 2, edges)
        with self.assertRaisesRegex(RuntimeError, "boost_ut_link"):
            check("boost_ut", "clean", "multi-binary", 2, edges)

    def test_header_only_removes_inline_translation_units(self) -> None:
        for layout in ("multi-tu", "multi-binary"):
            with self.subTest(layout=layout), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                args = (root, ROOT, 3, layout, 2, "unused", "unused")
                bench_case_layout_scale.write_scale_project(*args, gentest_layout="inline")
                self.assertEqual(len(list(root.glob("gentest_cases_*.cpp"))), 2)

                bench_case_layout_scale.write_scale_project(*args, gentest_layout="header-only")
                self.assertEqual(list(root.glob("gentest_cases_*.cpp")), [])
                cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
                for shard in ("000", "001"):
                    header = root / f"gentest_cases_{shard}.hpp"
                    self.assertIn("inline void case_", header.read_text(encoding="utf-8"))
                    self.assertIn(f'"{header.name}"', cmake)
                    self.assertNotIn(f'"{header.stem}.cpp"', cmake)

    def test_assertions_header_for_out_of_line_bodies(self) -> None:
        parser = bench_case_layout_scale.argument_parser()
        self.assertEqual(parser.parse_args(["--layout", "multi-tu"]).gentest_header, "test.h")
        args = parser.parse_args([
            "--layout", "multi-tu", "--gentest-layout", "declarations",
            "--gentest-header", "assertions.h", "--gentest-pch",
        ])
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            bench_case_layout_scale.write_scale_project(
                root, ROOT, 2, args.layout, 1, "unused", "unused",
                gentest_layout=args.gentest_layout, header=args.gentest_header, pch=args.gentest_pch,
            )
            body = (root / "gentest_cases_000.cpp").read_text(encoding="utf-8")
            declarations = (root / "gentest_cases_000.hpp").read_text(encoding="utf-8")
            cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
            self.assertIn('#include "gentest/assertions.h"', body)
            self.assertNotIn("gentest/test.h", body)
            self.assertNotIn("gentest/assertions.h", declarations)
            self.assertIn("target_precompile_headers(gentest_scale_bodies PRIVATE <gentest/assertions.h>)", cmake)

    def test_explicit_header_scans_and_isolated_edits(self) -> None:
        for layout in ("multi-tu", "multi-binary"):
            with self.subTest(layout=layout), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                bench_case_layout_scale.write_scale_project(
                    root, ROOT, 3, layout, 2, "unused", "unused", gentest_layout="declarations", header="runner.h"
                )
                cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
                self.assertEqual(cmake.count('SOURCES "gentest_cases_'), 1 if layout == "multi-tu" else 2)
                for shard in ("000", "001"):
                    self.assertIn(f'"gentest_cases_{shard}.hpp"', cmake)

                header = root / "gentest_cases_000.hpp"
                body = header.with_suffix(".cpp")
                original = header.read_text(encoding="utf-8")
                self.assertIn("void case_000000();", original)
                self.assertNotIn("runner.h", original)
                self.assertIn("gentest/runner.h", body.read_text(encoding="utf-8"))

                bench_case_layout_scale.edit_case(root, "gentest", True, "body")
                self.assertEqual(original, header.read_text(encoding="utf-8"))
                edited = body.read_text(encoding="utf-8")
                self.assertIn("EXPECT_EQ(42, 42)", edited)

                bench_case_layout_scale.edit_case(root, "gentest", True, "declaration")
                self.assertEqual(edited, body.read_text(encoding="utf-8"))
                self.assertEqual(header.read_text(encoding="utf-8"), original.replace("case/000000", "case/000000Edited"))

    def test_clean_removes_pch_and_body_objects_but_preserves_configure_inputs(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            bodies = root / "CMakeFiles" / "gentest_scale_bodies.dir"
            bodies.mkdir(parents=True)
            generated = root / "gentest_generated"
            generated.mkdir()
            for name in ("cases_mock_registry.hpp", "cases_mock_impl__domain_0000_header.hpp"):
                (generated / name).touch()

            inputs = ["cmake_pch.hxx", "cmake_pch.hxx.cxx"]
            for name in inputs + ["cmake_pch.hxx.pch", "cmake_pch.hxx.gch", "gentest_cases_000.cpp.o"]:
                (bodies / name).write_text(name, encoding="utf-8")

            bench_case_layout_scale.clean_framework_outputs(root, "gentest", "multi-tu", 1)
            self.assertEqual(list(generated.iterdir()), [])
            self.assertCountEqual([path.name for path in bodies.iterdir()], inputs)
            for name in inputs:
                self.assertEqual((bodies / name).read_text(encoding="utf-8"), name)

    def test_msvc_pch_creation_is_separate_from_body_compilation(self) -> None:
        directory = r"CMakeFiles\gentest_scale_bodies.dir"
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / ".ninja_log").write_text(
                f"0\t30\t1\t{directory}\\cmake_pch.cxx.obj\t123\n"
                f"30\t40\t2\t{directory}\\gentest_cases_000.cpp.obj\t456\n",
                encoding="utf-8",
            )
            categories = bench_case_layout_scale.summarize_ninja_log(root)["categories"]
            self.assertEqual(set(categories), {"gentest_pch", "gentest_body_compile"})
            self.assertEqual(categories["gentest_pch"]["summed_edge_s"], 0.030)
            bench_case_layout_scale.check_pch_edges(categories, "clean", 1)

    def test_pch_edges_distinguish_clean_and_edit_builds(self) -> None:
        directory = "CMakeFiles/gentest_scale_bodies.dir/"
        for name in ("cmake_pch.hxx.pch", "cmake_pch.hxx.gch"):
            self.assertEqual(bench_case_layout_scale.classify_outputs([directory + name]), "gentest_pch")
        self.assertEqual(bench_case_layout_scale.classify_outputs([directory + "gentest_cases_000.cpp.o"]), "gentest_body_compile")

        clean = {"gentest_pch": {"count": 1}, "gentest_body_compile": {"count": 2}}
        edit = {"gentest_body_compile": {"count": 1}}
        bench_case_layout_scale.check_pch_edges(clean, "clean", 2)
        bench_case_layout_scale.check_pch_edges({}, "noop", 2)
        for scenario in ("body", "declaration"):
            bench_case_layout_scale.check_pch_edges(edit, scenario, 2)
            with self.assertRaisesRegex(RuntimeError, "gentest_pch"):
                bench_case_layout_scale.check_pch_edges(clean, scenario, 2)
        with self.assertRaisesRegex(RuntimeError, "gentest_pch"):
            bench_case_layout_scale.check_pch_edges(edit, "clean", 2)
        with self.assertRaisesRegex(RuntimeError, "gentest_body_compile"):
            bench_case_layout_scale.check_pch_edges(clean, "clean", 3)

    def test_incremental_mode_reads_only_generator_arguments(self) -> None:
        generator = 'cd build && "/tools with spaces/gentest_codegen" --tu-out-dir generated'
        other = "gentest_codegen validate-artifact-manifest --incremental"
        for option in ("--output-dir", "--tu-out-dir"):
            command = generator.replace("--tu-out-dir", option)
            self.assertEqual(bench_case_layout_scale.incremental_mode(command + " --incremental", 1), "ON")
        commands = f"{generator} -- --incremental\n{generator} && {other}"
        self.assertEqual(bench_case_layout_scale.incremental_mode(commands, 2), "OFF")

        for commands in (other, generator, f"{generator}\n{generator} --incremental"):
            with self.subTest(commands=commands), self.assertRaises(RuntimeError):
                bench_case_layout_scale.incremental_mode(commands, 2)

    def test_incremental_mode_reads_only_referenced_ninja_wrappers(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "build with spaces"
            files = root / "CMakeFiles"
            files.mkdir(parents=True)
            name = "tu_0000_cases.header_registration.gentest.cpp-49efd39.bat"
            command = rf'cd /D "{root}" && CMakeFiles\{name} && cmake -E cmake_transform_depfile Ninja'
            generator = r'"C:\Program Files\gentest_codegen.exe" --tu-out-dir generated'
            (files / "stale.bat").write_text(generator, encoding="utf-8")

            for flag, expected in (("", "OFF"), (" --incremental", "ON")):
                with self.subTest(expected=expected):
                    (files / name).write_bytes(f"@echo off\r\n{generator}{flag} -- --incremental\r\n".encode())
                    self.assertEqual(bench_case_layout_scale.incremental_mode(command, 1, root), expected)

            direct = f'{generator} --incremental'
            self.assertEqual(bench_case_layout_scale.incremental_mode(f"{command}\n{direct}", 2, root), "ON")
            with self.assertRaises(RuntimeError):
                bench_case_layout_scale.incremental_mode(f"{command}\n{generator}", 2, root)

    def test_incremental_mode_reads_response_files(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            response = Path(tmp) / "suite.codegen.Debug.rsp"
            command = f'cd build && gentest_codegen "@{response}" -- --incremental'
            for flag, expected in (("", "OFF"), ('"--incremental"\n', "ON")):
                with self.subTest(expected=expected):
                    response.write_text(f'"--tu-out-dir"\n"generated"\n{flag}"cases.hpp"\n', encoding="utf-8")
                    self.assertEqual(bench_case_layout_scale.incremental_mode(command, 1), expected)

    def test_unchanged_build_warns_on_recompilation(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)

            def rebuild(command, **kwargs):
                (root / ".ninja_log").write_text("1\t51\t1\tCMakeFiles/gtest_scale.dir/cases.cpp.o\t123\n", encoding="utf-8")
                return subprocess.CompletedProcess(command, 0)

            with patch.object(subprocess, "run", side_effect=rebuild), patch.object(bench_case_layout_scale, "log") as log:
                result = bench_case_layout_scale.time_framework(root, root, "gtest", "multi-tu", "noop", 1, {}, 2)
            self.assertIn("WARNING: unchanged gtest_scale sample 2", log.call_args.args[0])
            self.assertEqual(result["ninja_log"]["categories"]["gtest_tu_compile"]["count"], 1)

    def test_scale_detects_stale_registration_after_rename(self) -> None:
        stale = [("scale/shard_000/case/000000", False)]
        with patch.object(bench_case_layout_scale, "run_inventory", return_value=stale):
            with self.assertRaisesRegex(ValueError, "000000Edited"):
                bench_case_layout_scale.verify_scale(ROOT, "gentest", "multi-tu", [range(1)], {}, renamed=True)


class ModuleTargetTests(unittest.TestCase):
    def test_import_changes_preserve_test_bodies_and_shared_fixture(self) -> None:
        args = argparse.Namespace(targets=2, shards=1, groups_per_file=2)
        with tempfile.TemporaryDirectory() as tmp:
            bodies = set()
            for layout in ("full", "body", "assertions"):
                src = Path(tmp) / layout
                bench_module_targets.generate(src, args, layout)
                self.assertIn("struct Basket", (src / "basket.inc").read_text())
                for target in ("suite_1", "suite_2"):
                    base = src / target / "gentest_cases_000"
                    interface = base.with_suffix(".cppm").read_text()
                    self.assertEqual(interface.count('#include "../basket.inc"'), 2)
                    self.assertEqual("import gentest;" in interface, layout == "full")
                    body = base.with_suffix(".cpp").read_text()
                    module = "gentest" if layout in ("full", "body") else "gentest.assertions"
                    self.assertIn(f"import {module};\nimport std;", body)
                    bodies.add(body.replace(f"import {module};", ""))
            self.assertEqual(len(bodies), 1)

    def test_second_target_reuses_providers_but_builds_its_own_registration_module(self) -> None:
        outputs = ["suite_2/gentest_scale", "suite_2/gentest_cases_000.cpp.o",
                   "suite_2/gentest_cases_000.cppm.o", "suite_2/orders000.pcm",
                   "suite_2/tu_0000_gentest_cases_000.registration.gentest.cpp", "suite_2/tu_0000_gentest_cases_000.registration.gentest.cpp.o"]
        bench_module_targets.account(outputs, "", "second", "assertions", ["suite_2"], 1)
        module = ["suite_2/CMakeFiles/registration.cppm.o", "suite_2/CMakeFiles/gentest_registration.pcm"]
        bench_module_targets.account([*outputs, *module], "", "second", "assertions", ["suite_2"], 1, mode="private")
        for invalid in (outputs, [*outputs, module[0]], [*outputs, *module, *module]):
            with self.assertRaises(RuntimeError):
                bench_module_targets.account(invalid, "", "second", "assertions", ["suite_2"], 1, mode="private")

        for extra in ("gentest.bmi", "CMakeFiles/gentest_registration.pcm", "suite_1/tu_0000_gentest_cases_000.registration.gentest.cpp.o"):
            with self.subTest(extra=extra), self.assertRaises(RuntimeError):
                bench_module_targets.account([*outputs, extra], "", "second", "assertions", ["suite_2"], 1)
        with self.assertRaises(RuntimeError):
            bench_module_targets.account(outputs, "", "fixture", "assertions", ["suite_1", "suite_2"], 1)
        with self.assertRaises(RuntimeError):
            bench_module_targets.account(outputs, "module precompile command for 'gentest.assertions'", "second",
                                         "assertions", ["suite_2"], 1)

    def test_installed_registration_bmi_is_built_once_per_tree(self) -> None:
        registration = "CMakeFiles/gentest__registration@synth_0.dir/reg.bmi"
        providers = ["gentest__gentest@synth_0.dir/gentest.bmi", "@cmake_cxx_std@synth_0.dir/std.bmi"]
        suites = ["suite_1", "suite_2"]
        files = ["gentest_scale", "gentest_cases_000.cpp.o", "gentest_cases_000.cppm.o", "orders000.pcm",
                 "tu_0000_gentest_cases_000.registration.gentest.cpp", "tu_0000_gentest_cases_000.registration.gentest.cpp.o"]
        first, second = [[f"{suite}/{name}" for name in files] for suite in suites]
        for step, targets, outputs in (
            ("first", suites[:1], first + providers + [registration]),
            ("second", suites[1:], second),
            ("all", suites, first + second + providers + [registration]),
            ("noop", suites, []),
            ("body", suites, ["suite_1/gentest_cases_000.cpp.o", "suite_1/gentest_scale"]),
            ("fixture", suites, first + second),
        ):
            with self.subTest(step=step):
                bench_module_targets.account(outputs, "", step, "assertions", targets, 1, mode="installed")
                for extra in (registration, "suite_1/registration.cppm.o", "suite_1/gentest_registration.pcm"):
                    with self.assertRaises(RuntimeError):
                        bench_module_targets.account(outputs + [extra], "", step, "assertions", targets, 1, mode="installed")
                if step in ("first", "all"):
                    with self.assertRaises(RuntimeError):
                        bench_module_targets.account(outputs[:-1], "", step, "assertions", targets, 1, mode="installed")

    def test_body_edit_rebuilds_only_edited_implementation_and_link(self) -> None:
        targets = ["suite_1", "suite_2"]
        outputs = ["suite_1/gentest_cases_000.cpp.o", "suite_1/gentest_scale"]
        bench_module_targets.account(outputs, "", "body", "full", targets, 2)
        for extra in ("suite_1/orders000.pcm", "suite_2/gentest_scale", "suite_1/a.registration.gentest.cpp"):
            with self.subTest(extra=extra), self.assertRaises(RuntimeError):
                bench_module_targets.account(outputs + [extra], "", "body", "full", targets, 2)
        with self.assertRaises(RuntimeError):
            bench_module_targets.account(["a.ddi"], "", "noop", "full", targets, 2)


class FrameworkComparisonTests(unittest.TestCase):
    def test_module_sources_preserve_mixed_cases_and_import_frameworks(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "src"
            bench_mixed_suite.write_sources(src, 2, 2)
            bench_case_layout_scale.write_boost_ut_main(src)
            for framework in ("gentest", "boost_ut"):
                body = src / f"{framework}_cases_001.cpp"
                original = body.read_text()
                bench_frameworks.use_modules(src, framework, "mixed")
                for group in ("orders_002", "orders_003"):
                    start = original.index(f"namespace {group} {{")
                    end = original.index(f"}} // namespace {group}", start)
                    self.assertIn(original[start:end], body.read_text())
                self.assertNotIn("#include <boost/ut.hpp>", body.read_text())
                self.assertNotIn("#include \"gentest/", body.read_text())

            interface = (src / "gentest_cases_001.cppm").read_text()
            self.assertIn("export module orders001;", interface)
            self.assertIn("export namespace orders_003", interface)
            self.assertEqual(interface.count("struct Basket"), 2)
            self.assertIn("import gentest;\nimport std;", (src / "gentest_cases_001.cpp").read_text())
            for name in ("boost_ut_main.cpp", "boost_ut_cases_001.cpp"):
                self.assertIn("import boost.ut;", (src / name).read_text())

    def test_add_inserts_one_equality_case_in_the_first_shard(self) -> None:
        args = argparse.Namespace(shards=2, count=5, groups_per_file=2)
        for variant in bench_frameworks.VARIANTS:
            framework = variant.removesuffix("-modules")
            for workload in ("simple", "mixed"):
                with self.subTest(variant=variant, workload=workload), tempfile.TemporaryDirectory() as tmp:
                    src = Path(tmp) / "src"
                    bench_frameworks.generate(src, variant, workload, args)
                    body = src / f"{framework}_cases_000.cpp"
                    if workload == "mixed":
                        body.write_text(body.read_text().replace("17 + 25", "25 + 17", 1))
                    else:
                        bench_case_layout_scale.edit_case(src, framework, True, "body")
                    before = {p: p.read_text() for p in src.iterdir()}

                    bench_frameworks.add_case(src, variant, workload, args.count)
                    self.assertEqual(set(src.iterdir()), set(before))
                    changed = {p for p in before if before[p] != p.read_text()}
                    expected = {body}
                    if framework == "gentest":
                        header = body.with_suffix(".cppm" if variant.endswith("-modules") else ".hpp")
                        expected.add(header)
                        declaration = "void equality();" if workload == "mixed" else "void case_000005();"
                        self.assertEqual(header.read_text().count(declaration), 1)
                    self.assertEqual(changed, expected)

                    # Removing each insertion must recover the previously edited source.
                    for path in changed:
                        current = path.read_text()
                        insertion = [line for line in current.splitlines(keepends=True) if line not in before[path]]
                        self.assertEqual(len(insertion), 1)
                        self.assertEqual(current.replace(insertion[0], ""), before[path])
                        if path == body:
                            value = 42 if workload == "mixed" else 5
                            self.assertRegex(insertion[0], f"{value}(, | == ){value}")
                            if workload == "mixed":
                                self.assertEqual(insertion[0].count('record("orders_000", "equality")'), 1)

    def test_add_preserves_uneven_shard_assignments_in_the_inventory(self) -> None:
        # Splitting six tests afresh would place the new case in shard 1.
        original = [(f"ScaleShard000.Case{i:06d}", False) for i in (0, 1, 2)]
        original.extend((f"ScaleShard001.Case{i:06d}", False) for i in (3, 4))
        added = [*original, ("ScaleShard000.Case000005", False)]
        args = argparse.Namespace(shards=2, count=5, jobs=1)
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "build").mkdir()
            (root / "build/settings.txt").write_text("version=1\ncompiler=clang\nflags=-O3\n")
            with patch.object(bench_frameworks, "run"), patch.object(bench_frameworks, "account"), \
                    patch.object(bench_case_layout_scale, "run_inventory", side_effect=[original, original, added]) as run:
                times = bench_frameworks.measure(root, "gtest", "simple", args, {})
            self.assertEqual(list(times), ["clean", "noop", "body", "add"])
            self.assertEqual(run.call_count, 3)

    def test_add_requires_registration_for_the_edited_gentest_shard(self) -> None:
        for variant, kind, interface in (
            ("gentest", "header_registration", []),
            ("gentest-modules", "registration", ["gentest_cases_000.cppm.o", "orders000.pcm"]),
        ):
            first = f"tu_0000_gentest_cases_000.{kind}.gentest.cpp"
            second = f"tu_0001_gentest_cases_001.{kind}.gentest.cpp"
            outputs = ["gentest_scale", "gentest_cases_000.cpp.o", *interface, first, first + ".o"]
            for extra in ([second], [second, second + ".o"]):
                bench_frameworks.account([{"outputs": outputs + extra}], variant, "add", 2)
            for missing in outputs:
                with self.subTest(variant=variant, missing=missing), self.assertRaises(RuntimeError):
                    remaining = [x for x in outputs if x != missing]
                    bench_frameworks.account([{"outputs": remaining + [second, second + ".o"]}], variant, "add", 2)
            for extra in ("gentest_cases_001.cpp.o", "gentest.bmi", "orders001.pcm", first + ".o"):
                with self.subTest(variant=variant, extra=extra), self.assertRaises(RuntimeError):
                    bench_frameworks.account([{"outputs": outputs + [extra]}], variant, "add", 2)

    def test_add_reuses_boost_ut_module_and_main(self) -> None:
        outputs = ["boost_ut_scale", "boost_ut_cases_000.cpp.o"]
        bench_frameworks.account([{"outputs": outputs}], "boost_ut-modules", "add", 2)
        for extra in ("boost_ut_cases_001.cpp.o", "ut.cppm.o", "boost_ut_main.cpp.o", "std.bmi"):
            with self.subTest(extra=extra), self.assertRaises(RuntimeError):
                bench_frameworks.account([{"outputs": outputs + [extra]}], "boost_ut-modules", "add", 2)

    def test_clean_requires_each_framework_interface_and_registration(self) -> None:
        std = "CMakeFiles/@cmake_cxx_std@synth_0.dir/std.bmi"
        for variant, outputs in (
            ("gentest-modules", ["gentest_scale", "gentest_cases_000.cpp.o", "gentest_cases_000.cppm.o",
                                 "a.registration.gentest.cpp", "a.registration.gentest.cpp.o",
                                 "CMakeFiles/gentest__gentest@synth_0.dir/gentest.bmi", std]),
            ("boost_ut-modules", ["boost_ut_scale", "boost_ut_cases_000.cpp.o", "boost_ut_main.cpp.o", "ut.cppm.o", std]),
        ):
            bench_frameworks.account([{"outputs": outputs}], variant, "clean", 1)
            if variant == "gentest-modules":
                shared = outputs + ["gentest_import.cpp.o", "gentest_import_std.cpp.o"]
                bench_frameworks.account([{"outputs": shared}], variant, "clean", 1)
                for invalid in (shared[:-1], shared + [std], shared + [outputs[-2]]):
                    with self.assertRaises(RuntimeError):
                        bench_frameworks.account([{"outputs": invalid}], variant, "clean", 1)
            for missing in outputs:
                with self.subTest(variant=variant, missing=missing), self.assertRaises(RuntimeError):
                    bench_frameworks.account([{"outputs": [x for x in outputs if x != missing]}], variant, "clean", 1)

    def test_clean_requires_one_private_registration_module_when_planned(self) -> None:
        outputs = ["gentest_scale", "CMakeFiles/gentest__gentest@synth_0.dir/gentest.bmi",
                   "CMakeFiles/@cmake_cxx_std@synth_0.dir/std.bmi"]
        for shard in range(12):
            outputs.extend([f"gentest_cases_{shard:03}.cpp.o", f"gentest_cases_{shard:03}.cppm.o",
                            f"tu_{shard}.registration.gentest.cpp", f"tu_{shard}.registration.gentest.cpp.o"])

        obj = "CMakeFiles/gentest_scale.dir/registration.cppm.o"
        pcm = "CMakeFiles/gentest_scale.dir/gentest_registration.pcm"
        bench_frameworks.account([{"outputs": outputs + [obj, pcm]}], "gentest-modules", "clean", 12, mode="private")
        for extra in ([], [obj], [pcm], [obj, obj, pcm], [obj, pcm, pcm]):
            with self.subTest(extra=extra), self.assertRaises(RuntimeError):
                bench_frameworks.account([{"outputs": outputs + extra}], "gentest-modules", "clean", 12, mode="private")

        bmi = "CMakeFiles/gentest__registration@synth_0.dir/123.bmi"
        bench_frameworks.account([{"outputs": outputs + [bmi]}], "gentest-modules", "clean", 12, mode="installed")
        for extra in ([], [bmi, bmi], [bmi, obj], [bmi, pcm]):
            with self.subTest(extra=extra), self.assertRaises(RuntimeError):
                bench_frameworks.account([{"outputs": outputs + extra}], "gentest-modules", "clean", 12, mode="installed")

        # A package using ordinary registration must not build either artifact.
        bench_frameworks.account([{"outputs": outputs}], "gentest-modules", "clean", 12)
        for extra in ([obj], [pcm], [obj, pcm], [bmi]):
            with self.subTest(extra=extra), self.assertRaises(RuntimeError):
                bench_frameworks.account([{"outputs": outputs + extra}], "gentest-modules", "clean", 12)

    def test_edit_reuses_all_modules_and_registration(self) -> None:
        outputs = ["gentest_scale", "gentest_cases_000.cpp.o"]
        bench_frameworks.account([{"outputs": outputs}], "gentest-modules", "body", 8)
        for extra in ("gentest.bmi", "orders000.pcm", "a.gentest.cpp", "gentest_cases_001.cpp.o", "main.cpp.o"):
            with self.subTest(extra=extra), self.assertRaises(RuntimeError):
                bench_frameworks.account([{"outputs": outputs + [extra]}], "gentest-modules", "body", 8)
        with self.assertRaises(RuntimeError):
            bench_frameworks.account([{"outputs": ["suite"]}], "gentest-modules", "noop", 8)


class AddCasePlotTests(unittest.TestCase):
    def setUp(self) -> None:
        # Distinguish the two workloads, the module variant and the preceding edit.
        samples = []
        for value in (5, 1, 2, 6, 4, 7, 3):
            samples.append({
                workload: {
                    variant: {"body": 99, "add": value + offset + (1 if variant == "gentest-modules" else 0)}
                    for variant in bench_frameworks.VARIANTS
                }
                for workload, offset in (("simple", 0), ("mixed", 2))
            })

        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.csv = Path(tmp.name) / "data" / "times.csv"
        report = dict(count=5000, shards=8, jobs=8, groups_per_file=3, samples=samples)
        plot_add_case.write_csv(self.csv, report)

    def test_plots_only_the_add_rebuilds(self) -> None:
        results = plot_add_case.read_csv(self.csv)
        self.assertEqual(len(results), 14)
        self.assertEqual(results["equality", "gentest", "headers"], (4, 1, 7))
        self.assertEqual(results["mixed", "gentest", "modules"], (7, 4, 10))

        # A fresh checkout has no build directory when redrawing from the CSV.
        svg = self.csv.parent.parent / "build" / "times.svg"
        with patch.object(sys, "argv", ["plot_add_case.py", "--csv", str(self.csv), "--svg", str(svg)]):
            plot_add_case.main()
        figure = ET.parse(svg)
        labels = [node.text for node in figure.findall("{http://www.w3.org/2000/svg}text")]
        self.assertIn("7.00 s", labels)
        self.assertIn("4.00–10.00", labels)
        self.assertNotIn("99.00 s", labels)

    def test_rejects_missing_duplicate_or_inconsistent_measurements(self) -> None:
        rows = self.csv.read_text().splitlines()
        inconsistent = [*rows[:-1], rows[-1].rsplit(",", 1)[0] + ",123"]
        for bad in (rows[:-1], rows + [rows[1]], inconsistent):
            self.csv.write_text("\n".join(bad))
            with self.assertRaises(ValueError):
                plot_add_case.read_csv(self.csv)


class MixedSuiteTests(unittest.TestCase):
    def test_expanded_inputs_and_types_must_each_run_once(self) -> None:
        names = ["addition/0", "basket/0", "label/0", "ordering/0", "contains/0", "bounds/0",
                 "int/0", "long/0", "subtotal/1", "subtotal/2", "subtotal/3", "subtotal/5"]
        markers = ["mixed/orders_000/" + name for name in names]
        bench_mixed_suite.check_runs("framework output\n" + "\n".join(reversed(markers)), 1)

        extra = "mixed/orders_000/equality/0"
        bench_mixed_suite.check_runs("\n".join([*markers, extra]), 1, added=True)
        with self.assertRaises(RuntimeError):
            bench_mixed_suite.check_runs(extra, 0, added=True)
        for wrong in (markers, [*markers, extra, extra], [*markers[1:], extra, extra]):
            with self.assertRaisesRegex(RuntimeError, "equality"):
                bench_mixed_suite.check_runs("\n".join(wrong), 1, added=True)

        # The total count stays correct if a duplicate masks a missing input.
        for missing in ("long/0", "subtotal/5"):
            wrong = "\n".join(markers).replace(missing, "int/0")
            with self.subTest(missing=missing), self.assertRaisesRegex(RuntimeError, missing):
                bench_mixed_suite.check_runs(wrong, 1)
        with self.assertRaises(RuntimeError):
            bench_mixed_suite.check_runs("", 0)

    def test_sources_have_disjoint_groups_and_one_edit_per_group(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "src"
            bench_mixed_suite.write_project(src, 2, 2)
            for framework in ("gentest", "gtest", "doctest", "boost_ut", "catch2"):
                with self.subTest(framework=framework):
                    first = (src / f"{framework}_cases_000.cpp").read_text()
                    second = (src / f"{framework}_cases_001.cpp").read_text()
                    self.assertEqual(first.count("17 + 25"), 2)
                    self.assertIn('record("orders_001", "addition")', first)
                    self.assertNotIn("orders_001", second)
                    self.assertIn('record("orders_003", "subtotal", quantity)', second)

    def test_mixed_clean_clears_discovery_only_for_gentest(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            cache = build / "gentest_generated" / ".gentest-discovery"
            cache.mkdir(parents=True)
            (cache / "0.bin").write_bytes(b"stale")
            bench_mixed_suite.clean(build, "catch2", 2)
            self.assertTrue((cache / "0.bin").exists())
            bench_mixed_suite.clean(build, "gentest", 2)
            self.assertFalse(cache.exists())

    def test_unexpected_work_or_missing_registration_invalidates_sample(self) -> None:
        check = bench_mixed_suite.check_actions
        edit = {"gentest_tu_compile": 1, "gentest_link": 1}
        check("gentest", "body", 2, edit)
        with self.assertRaises(RuntimeError):
            check("gentest", "noop", 2, edit)
        with self.assertRaises(RuntimeError):
            check("gentest", "body", 2, dict(edit, gentest_codegen=1))
        with self.assertRaises(RuntimeError):
            check("gentest", "clean", 2, {"gentest_tu_compile": 4, "gentest_link": 1})


class BenchmarkInventoryTests(unittest.TestCase):
    def test_junit_inventory_checks_executed_names_and_skips(self) -> None:
        for framework, skip in [("catch2", "<testcase name='b'><skipped/></testcase>"),
                                ("boost_ut", "<testcase name='b' skipped='1'/>")]:
            xml = f"<testsuites><testsuite tests='9'><testcase name='a'/>{skip}</testsuite></testsuites>"
            with self.subTest(framework=framework), patch.object(subprocess, "run") as run:
                run.return_value.stdout = xml
                actual = bench_inventory.run_inventory(ROOT / "suite", framework, {})
                self.assertEqual(actual, [("a", False), ("b", True)])
                with self.assertRaisesRegex(ValueError, "Missing"):
                    bench_inventory.check_inventory(framework, [("a", False), ("b", False)], actual)

    def test_junit_inventory_rejects_failures_even_with_zero_exit_status(self) -> None:
        for framework, failure in [
            ("catch2", "<testcase name='a'><failure/></testcase>"),
            ("boost_ut", "<testcase name='a' status='FAILED'/>"),
            ("boost_ut", "<testcase name='a' failures='1' errors='1'/>"),
        ]:
            with self.subTest(failure=failure), patch.object(subprocess, "run") as run:
                run.return_value.stdout = f"<testsuite>{failure}</testsuite>"
                with self.assertRaisesRegex(ValueError, "a failed"):
                    bench_inventory.run_inventory(ROOT / "suite", framework, {})

    def test_rejects_empty_or_duplicate_cases(self) -> None:
        case = ("test", False)
        for expected, actual in [([], []), ([case, case], [case, case]), ([case, ("other", False)], [case, case])]:
            with self.subTest(expected=expected), self.assertRaises(ValueError):
                bench_inventory.check_inventory("tests", expected, actual)


class ParallelOutputTests(unittest.TestCase):
    def test_replay_overrides_configured_jobs_and_forces_fresh_discovery(self) -> None:
        command = "gentest_codegen --jobs=1 --incremental --reuse-modules a.cpp b.cpp c.cpp"
        with patch("verify_codegen_parallel.subprocess.run") as run:
            run.return_value = subprocess.CompletedProcess([], 0, stderr=b"gentest_codegen: parse wave workers=2\n")
            verify_codegen_parallel.run_codegen(command, 4)
            self.assertEqual(run.call_args.args[0].split(), ["gentest_codegen", "--jobs=4", "a.cpp", "b.cpp", "c.cpp"])
            self.assertEqual(run.call_args.kwargs["env"]["GENTEST_CODEGEN_LOG_PARSE_POLICY"], "1")

    def test_replay_rejects_serial_or_missing_work(self) -> None:
        with patch("verify_codegen_parallel.subprocess.run") as run:
            for log in (b"", b"gentest_codegen: parse wave workers=1\n", b"gentest_codegen: forcing serial multi-TU parse"):
                run.return_value = subprocess.CompletedProcess([], 0, stderr=log)
                with self.assertRaisesRegex(ValueError, "parse workers"):
                    verify_codegen_parallel.run_codegen("gentest_codegen --jobs 1", 0)

    def test_benchmark_rejects_invalid_build_selectors_before_clean_build(self) -> None:
        for args in (["--build-dir", ""], ["--preset", ""], ["--preset", "release", "--build-dir", "build/debug-system"]):
            with self.subTest(args=args), patch.object(sys, "argv", ["bench_compile.py", *args]), \
                    patch("bench_compile.cmake_build") as build, patch("sys.stderr"):
                with self.assertRaises(SystemExit) as error:
                    bench_compile.main()
                self.assertEqual(error.exception.code, 2)
                build.assert_not_called()

    def test_compile_benchmark_runs_the_selected_ninja_configuration(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build = root / "build"
            (root / "CMakeLists.txt").write_text("""
cmake_minimum_required(VERSION 3.31)
project(bench NONE)
add_custom_target(gentest_codegen)
add_custom_command(OUTPUT $<CONFIG>/mock COMMAND ${CMAKE_COMMAND} -E touch $<CONFIG>/mock)
add_custom_command(OUTPUT $<CONFIG>/cases DEPENDS $<CONFIG>/mock
    COMMAND ${CMAKE_COMMAND} -E copy $<CONFIG>/mock $<CONFIG>/cases
    COMMENT "Running gentest_codegen for target gentest_unit_tests")
foreach(target IN ITEMS gentest_unit_tests gentest_unit-tests)
    string(MAKE_C_IDENTIFIER "${target}" identifier)
    string(SHA256 hash "${target}")
    string(SUBSTRING "${hash}" 0 12 suffix)
    add_custom_target(gentest_codegen_${identifier}_${suffix} DEPENDS $<CONFIG>/cases)
    add_custom_target(${target} DEPENDS $<CONFIG>/cases)
endforeach()
""")
            subprocess.run(["cmake", "-S", tmp, "-B", str(build), "-G", "Ninja Multi-Config"], check=True)
            mapping = bench_compile.generation_targets(build, "Debug")
            self.assertNotEqual(mapping["gentest_unit_tests"], mapping["gentest_unit-tests"])
            args = ["bench_compile.py", "--build-dir", str(build), "--config", "Debug", "--codegen-only", "--targets"]
            with patch.object(sys, "argv", [*args, "gentest_unit_tests"]):
                self.assertEqual(bench_compile.main(), 0)
            self.assertTrue((build / "Debug/cases").exists())
            self.assertFalse((build / "Release/cases").exists())
            results = json.loads((build / "compile_bench.json").read_text())
            self.assertEqual([entry["target"] for entry in results["generation"]["targets"]], ["gentest_unit_tests"])
            dry_run = subprocess.check_output(["cmake", "--build", str(build), "--config", "Debug",
                                               "--target", "gentest_unit_tests", "--", "-n"], text=True)
            self.assertNotIn("Running gentest_codegen", dry_run)

            for selection in ("gentest_unit_tests,missing", ""):
                with patch.object(sys, "argv", [*args, selection]), self.assertRaises(SystemExit) as error:
                    bench_compile.main()
                self.assertEqual(error.exception.code, 2)
                self.assertTrue((build / "Debug/cases").exists())

    def test_benchmark_checks_cache_before_clean_build(self) -> None:
        with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ, GENTEST_CODEGEN_FORCE_SERIAL_PARSE="0"):
            build = Path(tmp)
            (build / "CMakeCache.txt").write_text("GENTEST_CODEGEN_JOBS:STRING=AuTo\n")
            bench_compile.check_codegen_jobs(build, 0)
            with self.assertRaisesRegex(ValueError, "GENTEST_CODEGEN_JOBS=1"):
                bench_compile.check_codegen_jobs(build, 1)

            (build / "CMakeCache.txt").write_text("GENTEST_CODEGEN_JOBS:STRING=4\n")
            bench_compile.check_codegen_jobs(build, 4)
            with self.assertRaisesRegex(ValueError, "GENTEST_CODEGEN_JOBS=2"):
                bench_compile.check_codegen_jobs(build, 2)

    def test_collects_every_additive_output(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            output_dir = Path(tmp)
            registration_a = output_dir / "tu_0000.header_registration.gentest.cpp"
            registration_b = output_dir / "tu_0001.header_registration.gentest.cpp"
            manifest = output_dir / "target.artifact_manifest.json"
            mock_registry = output_dir / "target_mock_registry__domain.hpp"
            for path in (registration_a, registration_b, manifest, mock_registry):
                path.write_text(path.name, encoding="utf-8")

            command = " ".join(
                (
                    "gentest_codegen",
                    "--tu-out-dir",
                    str(output_dir),
                    "--header-registration-output",
                    str(registration_a),
                    "--textual-registration-output",
                    str(registration_b),
                    "--artifact-manifest",
                    str(manifest),
                    "--mock-domain-registry-output",
                    str(mock_registry),
                )
            )

            for option in ("--output-dir", "--tu-out-dir"):
                self.assertEqual(
                    set(verify_codegen_parallel.collect_outputs(command.replace("--tu-out-dir", option))),
                    {registration_a, registration_b, manifest, mock_registry},
                )


DIAGNOSTIC = "gentest_codegen: invalid_attrs.cpp:4: unknown gentest attribute 'unknown' (will_fail)"


@unittest.skipIf(os.name == "nt" or shutil.which("bash") is None, "the Bazel check scripts are POSIX shell tests")
class NegativeCodegenCheckScriptTests(unittest.TestCase):
    """The negative checks must fail unless codegen rejected the input itself."""

    # (stub exit code, stub stderr, whether the negative check may pass)
    OUTCOMES = (
        ("validation failure", 1, DIAGNOSTIC, True),
        ("crash", 139, "Segmentation fault", False),
        ("missing shared library", 127, "error while loading shared libraries: libclang-cpp.so", False),
        ("unrelated failure with the expected exit code", 1, "fatal error: 'gentest/runner.h' file not found", False),
        ("diagnostic with another exit code", 2, DIAGNOSTIC, False),
        ("unexpected success", 0, "", False),
    )

    def write_stub(self, path: Path, exit_code: int, stderr: str) -> None:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(f"#!/bin/sh\ncat >&2 <<'EOF'\n{stderr}\nEOF\nexit {exit_code}\n", encoding="utf-8")
        path.chmod(0o755)

    def test_runfiles_check_requires_the_validation_failure(self) -> None:
        for label, exit_code, stderr, passes in self.OUTCOMES:
            with self.subTest(label), tempfile.TemporaryDirectory() as tmp:
                runfiles = Path(tmp) / "runfiles"
                workspace = runfiles / "gentest"
                self.write_stub(workspace / "gen_tools" / "gentest_codegen", exit_code, stderr)
                (workspace / "tests" / "smoke").mkdir(parents=True)
                (workspace / "tests" / "smoke" / "invalid_attrs.cpp").write_text("", encoding="utf-8")
                (workspace / "include").mkdir()
                env = {**os.environ, "TEST_SRCDIR": str(runfiles), "TEST_WORKSPACE": "gentest", "TEST_TMPDIR": tmp}
                result = subprocess.run(
                    ["bash", str(SCRIPTS / "codegen_check_invalid.sh")], env=env, capture_output=True, text=True, check=False)
                self.assertEqual(result.returncode == 0, passes, result.stderr)

    def test_direct_check_requires_the_validation_failure(self) -> None:
        for label, exit_code, stderr, passes in self.OUTCOMES:
            with self.subTest(label), tempfile.TemporaryDirectory() as tmp:
                stub = Path(tmp) / "gentest_codegen"
                self.write_stub(stub, exit_code, stderr)
                env = {**os.environ, "TEST_TMPDIR": tmp}
                env.pop("TEST_SRCDIR", None)
                result = subprocess.run(
                    ["bash", str(SCRIPTS / "bazel_codegen_check.sh"), str(stub), "invalid"],
                    env=env, capture_output=True, text=True, check=False)
                self.assertEqual(result.returncode == 0, passes, result.stderr)


if __name__ == "__main__":
    unittest.main()
