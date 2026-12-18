#!/usr/bin/env python3
"""
Scale synthetic tests across consumer layout shapes.

This script complements bench_case_scale.py by keeping total test count fixed
while distributing cases across either:

  - multi-tu: one target binary with multiple test translation units
  - multi-binary: multiple target binaries, each with one test translation unit

Timed scope matches bench_case_scale.py: configure, framework/runtime builds,
and the gentest_codegen tool build are excluded. gentest timing includes
codegen execution, generated TU compilation, and final binary links.

Usage:
  python3 scripts/bench_case_layout_scale.py --gentest-prefix "$GENTEST_PREFIX" --layout multi-tu --shards 8
  python3 scripts/bench_case_layout_scale.py --gentest-prefix "$GENTEST_PREFIX" --layout multi-binary --shards 8
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

from bench_inventory import check_inventory, run_inventory

from bench_case_scale import (  # type: ignore[import-not-found]
    DEFAULT_DOCTEST_REPOSITORY,
    DEFAULT_DOCTEST_TAG,
    cmake_common_args,
    configure_and_build_codegen,
    git,
    linear_fit,
    median,
    median_category,
    parse_counts,
    repo_root,
    run,
)


DEFAULT_FRAMEWORKS = ("gentest", "gtest", "doctest")
EXTRA_LIBRARIES = {"catch2": "Catch2::Catch2WithMain", "boost_ut": "boost_ut_scale_main"}
TARGET_PREFIXES = {name: f"{name}_scale" for name in (*DEFAULT_FRAMEWORKS, *EXTRA_LIBRARIES)}


def log(message: str) -> None:
    print(message, flush=True)


def shard_ranges(count: int, requested_shards: int) -> list[range]:
    active = min(count, requested_shards)
    base = count // active
    remainder = count % active
    ranges: list[range] = []
    start = 0
    for shard in range(active):
        size = base + (1 if shard < remainder else 0)
        stop = start + size
        ranges.append(range(start, stop))
        start = stop
    return ranges


def quote_sources(names: list[str]) -> str:
    return "\n    ".join(f'"{name}"' for name in names)


def write_doctest_support(source_dir: Path, doctest_tag: str) -> None:
    # The pinned fork uses std::tuple_cat without including <tuple>.
    workaround = "#include <tuple>\n" if doctest_tag == DEFAULT_DOCTEST_TAG else ""
    (source_dir / "doctest_compat.hpp").write_text(
        f"#pragma once\n{workaround}#include <doctest/doctest.h>\n",
        encoding="utf-8",
    )
    (source_dir / "doctest_main.cpp").write_text(
        """#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest_compat.hpp"
""",
        encoding="utf-8",
    )


def write_gentest_cases(path: Path, case_range: range, shard: int, gentest_layout: str, header: str) -> None:
    declarations = gentest_layout == "declarations"
    namespace = f"scale::shard_{shard:03d}"
    start = f"namespace {namespace} {{"
    end = f"}} // namespace {namespace}\n"
    includes = [f'#include "gentest/{header}"', "using namespace gentest::asserts;", ""]
    lines = ["#pragma once", "", '#include "gentest/attributes.h"']
    source = [f'#include "{path.name}"']
    if declarations:
        source.extend([*includes, start])
    else:
        lines.extend(includes)
    lines.append(start)

    for idx in case_range:
        lines.append(f'[[using gentest: test("case/{idx:06d}")]]')
        signature = f"void case_{idx:06d}()"
        body = f"{signature} {{ EXPECT_EQ({idx}, {idx}); }}"
        if declarations:
            lines.append(signature + ";")
            source.append(body)
        else:
            lines.append("inline " + body)
    lines.append(end)
    if declarations:
        source.append(end)
    path.write_text("\n".join(lines), encoding="utf-8")
    if gentest_layout == "header-only":
        path.with_suffix(".cpp").unlink(missing_ok=True)
    else:
        path.with_suffix(".cpp").write_text("\n".join(source) + "\n", encoding="utf-8")


def write_gtest_cases(path: Path, case_range: range, shard: int) -> None:
    lines = [
        "#include <gtest/gtest.h>",
        "",
        f"namespace scale::shard_{shard:03d} {{",
        "",
    ]
    for idx in case_range:
        lines.extend(
            [
                f"TEST(ScaleShard{shard:03d}, Case{idx:06d}) {{",
                f"    EXPECT_EQ({idx}, {idx});",
                "}",
                "",
            ]
        )
    lines.append(f"}} // namespace scale::shard_{shard:03d}\n")
    path.write_text("\n".join(lines), encoding="utf-8")


def write_doctest_cases(path: Path, case_range: range, shard: int) -> None:
    lines = [
        '#include "doctest_compat.hpp"',
        "",
        f"namespace scale::shard_{shard:03d} {{",
        "",
    ]
    for idx in case_range:
        lines.extend(
            [
                f'TEST_CASE("case/{idx:06d}") {{',
                f"    CHECK_EQ({idx}, {idx});",
                "}",
                "",
            ]
        )
    lines.append(f"}} // namespace scale::shard_{shard:03d}\n")
    path.write_text("\n".join(lines), encoding="utf-8")


def write_catch2_cases(path: Path, indices: range) -> None:
    lines = ["#include <catch2/catch_test_macros.hpp>", ""]
    for idx in indices:
        lines.append(f'TEST_CASE("case/{idx:06d}") {{ CHECK({idx} == {idx}); }}')
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def write_boost_ut_cases(path: Path, indices: range, shard: int) -> None:
    lines = [
        "#include <boost/ut.hpp>",
        "using namespace boost::ut;",
        f'static suite<"shard_{shard:03d}"> cases = [] {{',
    ]
    for idx in indices:
        lines.append(f'    "case/{idx:06d}"_test = [] {{ expect(eq({idx}, {idx})); }};')
    lines.append("};")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def write_case_sources(
    source_dir: Path, ranges: list[range], gentest_layout: str, header: str, extras: tuple[str, ...] = (),
) -> dict[str, list[str]]:
    sources: dict[str, list[str]] = {"gentest": [], "gtest": [], "doctest": []}
    for shard, case_range in enumerate(ranges):
        gentest_name = f"gentest_cases_{shard:03d}.cpp"
        gentest_header_name = f"gentest_cases_{shard:03d}.hpp"
        gtest_name = f"gtest_cases_{shard:03d}.cpp"
        doctest_name = f"doctest_cases_{shard:03d}.cpp"
        write_gentest_cases(source_dir / gentest_header_name, case_range, shard, gentest_layout, header)
        write_gtest_cases(source_dir / gtest_name, case_range, shard)
        write_doctest_cases(source_dir / doctest_name, case_range, shard)
        sources["gentest"].append(gentest_header_name if gentest_layout == "header-only" else gentest_name)
        sources["gtest"].append(gtest_name)
        sources["doctest"].append(doctest_name)
        for framework in extras:
            path = source_dir / f"{framework}_cases_{shard:03d}.cpp"
            if framework == "catch2":
                write_catch2_cases(path, case_range)
            elif framework == "boost_ut":
                write_boost_ut_cases(path, case_range, shard)
            else:
                raise ValueError(f"Unknown framework {framework}")
            sources.setdefault(framework, []).append(path.name)
    return sources


def cmake_preamble(root: Path, count: int, layout: str, doctest_repository: str, doctest_tag: str) -> str:
    project_suffix = layout.replace("-", "_")
    return f"""cmake_minimum_required(VERSION 3.24)
project(gentest_gtest_{project_suffix}_scale_{count} LANGUAGES C CXX)

set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(gentest_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(GENTEST_BUILD_CODEGEN OFF CACHE BOOL "" FORCE)

if(GENTEST_SCALE_PREFIX)
    find_package(gentest CONFIG REQUIRED PATHS "${{GENTEST_SCALE_PREFIX}}" NO_DEFAULT_PATH)
else()
    add_subdirectory("{root}" gentest EXCLUDE_FROM_ALL)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTEST REQUIRED IMPORTED_TARGET gtest gtest_main)
file(WRITE "${{CMAKE_CURRENT_BINARY_DIR}}/versions.txt"
    "${{CMAKE_CXX_COMPILER}}\\n${{CMAKE_CXX_COMPILER_VERSION}}\\n${{GTEST_gtest_VERSION}}\\n")

include(FetchContent)
set(GENTEST_SCALE_DOCTEST_REPOSITORY "{doctest_repository}")
set(GENTEST_SCALE_DOCTEST_TAG "{doctest_tag}")
FetchContent_Declare(
    doctest_scale
    GIT_REPOSITORY "${{GENTEST_SCALE_DOCTEST_REPOSITORY}}"
    GIT_TAG "${{GENTEST_SCALE_DOCTEST_TAG}}"
)
FetchContent_MakeAvailable(doctest_scale)

add_library(doctest_scale_main STATIC doctest_main.cpp)
target_link_libraries(doctest_scale_main PUBLIC doctest::doctest)
target_compile_features(doctest_scale_main PUBLIC cxx_std_20)

"""


def scan_headers(declarations: bool, sources: list[str]) -> str:
    if not declarations:
        return ""
    return "SOURCES " + quote_sources([Path(name).with_suffix(".hpp").name for name in sources])


def write_multi_tu_cmake(
    source_dir: Path, declarations: bool, sources: dict[str, list[str]], preamble: str, pch_header: str | None,
) -> None:
    target = "add_executable(gentest_scale ${GENTEST_SCALE_SOURCES})"
    if pch_header:
        target = f"""add_library(gentest_scale_bodies OBJECT ${{GENTEST_SCALE_SOURCES}})
target_compile_features(gentest_scale_bodies PRIVATE cxx_std_20)
target_link_libraries(gentest_scale_bodies PRIVATE gentest::gentest)
target_precompile_headers(gentest_scale_bodies PRIVATE <gentest/{pch_header}>)

add_executable(gentest_scale)
target_link_libraries(gentest_scale PRIVATE gentest_scale_bodies)"""

    (source_dir / "CMakeLists.txt").write_text(
        preamble
        + f"""set(GENTEST_SCALE_SOURCES
    {quote_sources(sources["gentest"])})
set(GTEST_SCALE_SOURCES
    {quote_sources(sources["gtest"])})
set(DOCTEST_SCALE_SOURCES
    {quote_sources(sources["doctest"])})

{target}
target_link_libraries(gentest_scale PRIVATE gentest::gentest_main)
target_compile_features(gentest_scale PRIVATE cxx_std_20)
gentest_attach_codegen(gentest_scale
    OUTPUT_DIR "${{CMAKE_CURRENT_BINARY_DIR}}/gentest_generated"
    {scan_headers(declarations, sources["gentest"])})

add_executable(gtest_scale ${{GTEST_SCALE_SOURCES}})
target_link_libraries(gtest_scale PRIVATE PkgConfig::GTEST)
target_compile_features(gtest_scale PRIVATE cxx_std_20)

add_executable(doctest_scale ${{DOCTEST_SCALE_SOURCES}})
target_link_libraries(doctest_scale PRIVATE doctest_scale_main)
target_compile_features(doctest_scale PRIVATE cxx_std_20)
""",
        encoding="utf-8",
    )


def write_multi_binary_cmake(source_dir: Path, declarations: bool, sources: dict[str, list[str]], preamble: str) -> None:
    chunks = [preamble]
    gentest_targets: list[str] = []
    gtest_targets: list[str] = []
    doctest_targets: list[str] = []

    for shard, gentest_source in enumerate(sources["gentest"]):
        gtest_source = sources["gtest"][shard]
        doctest_source = sources["doctest"][shard]
        gentest_target = f"gentest_scale_{shard:03d}"
        gtest_target = f"gtest_scale_{shard:03d}"
        doctest_target = f"doctest_scale_{shard:03d}"
        gentest_targets.append(gentest_target)
        gtest_targets.append(gtest_target)
        doctest_targets.append(doctest_target)
        chunks.append(
            f"""
add_executable({gentest_target} "{gentest_source}")
target_link_libraries({gentest_target} PRIVATE gentest::gentest_main)
target_compile_features({gentest_target} PRIVATE cxx_std_20)
gentest_attach_codegen({gentest_target}
    OUTPUT_DIR "${{CMAKE_CURRENT_BINARY_DIR}}/gentest_generated_{shard:03d}"
    {scan_headers(declarations, [gentest_source])})

add_executable({gtest_target} "{gtest_source}")
target_link_libraries({gtest_target} PRIVATE PkgConfig::GTEST)
target_compile_features({gtest_target} PRIVATE cxx_std_20)

add_executable({doctest_target} "{doctest_source}")
target_link_libraries({doctest_target} PRIVATE doctest_scale_main)
target_compile_features({doctest_target} PRIVATE cxx_std_20)
"""
        )

    chunks.extend(
        [
            "\nadd_custom_target(gentest_scale_all DEPENDS " + " ".join(gentest_targets) + ")\n",
            "add_custom_target(gtest_scale_all DEPENDS " + " ".join(gtest_targets) + ")\n",
            "add_custom_target(doctest_scale_all DEPENDS " + " ".join(doctest_targets) + ")\n",
        ]
    )
    (source_dir / "CMakeLists.txt").write_text("".join(chunks), encoding="utf-8")


def write_boost_ut_main(source_dir: Path) -> None:
    (source_dir / "boost_ut_main.cpp").write_text(
        "#include <boost/ut.hpp>\n"
        "int main(int argc, const char** argv) {\n"
        "    return boost::ut::cfg<>.run({.argc = argc, .argv = argv});\n"
        "}\n",
        encoding="utf-8",
    )


def add_extra_targets(source_dir: Path, layout: str, sources: dict[str, list[str]], framework: str) -> None:
    # Build the Boost.UT entry point once, just like the other prebuilt runners.
    if framework == "boost_ut":
        write_boost_ut_main(source_dir)
        lines = [
            "find_package(ut 2.3.1 CONFIG REQUIRED)",
            "add_library(boost_ut_scale_main STATIC boost_ut_main.cpp)",
            "target_link_libraries(boost_ut_scale_main PUBLIC Boost::ut)",
            "target_compile_features(boost_ut_scale_main PUBLIC cxx_std_20)",
            'file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/boost_ut.version" "${ut_VERSION}")',
        ]
    else:
        lines = [
            "find_package(Catch2 3 CONFIG REQUIRED)",
            'file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/catch2.version" "${Catch2_VERSION}")',
        ]

    targets = framework_targets(framework, layout, len(sources[framework]))
    for shard, target in enumerate(targets):
        files = [sources[framework][shard]] if layout == "multi-binary" else sources[framework]
        lines.extend([
            f"add_executable({target} {quote_sources(files)})",
            f"target_link_libraries({target} PRIVATE {EXTRA_LIBRARIES[framework]})",
            f"target_compile_features({target} PRIVATE cxx_std_20)",
        ])
    if layout == "multi-binary":
        lines.append(f"add_custom_target({build_target(framework, layout)} DEPENDS {' '.join(targets)})")
    with (source_dir / "CMakeLists.txt").open("a", encoding="utf-8") as cmake:
        cmake.write("\n" + "\n".join(lines) + "\n")


def write_scale_project(
    source_dir: Path,
    root: Path,
    count: int,
    layout: str,
    shards: int,
    doctest_repository: str,
    doctest_tag: str,
    gentest_layout: str = "inline",
    header: str = "test.h",
    pch: bool = False,
    extras: tuple[str, ...] = (),
) -> int:
    source_dir.mkdir(parents=True, exist_ok=True)
    ranges = shard_ranges(count, shards)
    write_doctest_support(source_dir, doctest_tag)
    declarations = gentest_layout == "declarations"
    sources = write_case_sources(source_dir, ranges, gentest_layout, header, extras)
    preamble = cmake_preamble(root, count, layout, doctest_repository, doctest_tag)
    if layout == "multi-tu":
        write_multi_tu_cmake(source_dir, declarations, sources, preamble, header if pch else None)
    elif layout == "multi-binary":
        write_multi_binary_cmake(source_dir, declarations, sources, preamble)
    else:
        raise ValueError(f"unsupported layout: {layout}")
    for framework in extras:
        add_extra_targets(source_dir, layout, sources, framework)
    return len(ranges)


def executable_path(build_dir: Path, target: str) -> Path:
    suffix = ".exe" if os.name == "nt" else ""
    return build_dir / f"{target}{suffix}"


def framework_targets(framework: str, layout: str, active_shards: int) -> list[str]:
    prefix = TARGET_PREFIXES[framework]
    if layout == "multi-binary":
        return [f"{prefix}_{shard:03d}" for shard in range(active_shards)]
    return [prefix]


def build_target(framework: str, layout: str) -> str:
    prefix = TARGET_PREFIXES[framework]
    if layout == "multi-binary":
        return f"{prefix}_all"
    return prefix


def incremental_mode(commands: str, expected_generators: int, build_dir: Path | None = None) -> str:
    modes = []

    # CMake moves long Windows commands into batch files. Only inspect wrappers
    # referenced by this target, since older configurations can leave files behind.
    lines = commands.splitlines()
    if build_dir is not None:
        for line in commands.splitlines():
            for command in line.split(" && "):
                wrapper = re.match(r'^"?CMakeFiles[\\/]([^"\\/]+[.]bat)"?(?:\s|$)', command, re.IGNORECASE)
                if wrapper:
                    path = build_dir / "CMakeFiles" / wrapper[1]
                    lines.extend(path.read_text(encoding="utf-8", errors="replace").splitlines())

    for line in lines:
        # A Ninja rule can chain setup, generation and depfile conversion.
        for command in line.split(" && "):
            args = command.split(" -- ", 1)[0].split()
            if "gentest_codegen" in command and ("--output-dir" in args or "--tu-out-dir" in args):
                modes.append("--incremental" in args)
    if len(modes) != expected_generators or len(set(modes)) != 1:
        raise RuntimeError(f"Expected {expected_generators} consistent generator commands, found incremental flags {modes}")
    return "ON" if modes[0] else "OFF"


def clean_framework_outputs(build_dir: Path, framework: str, layout: str, active_shards: int) -> None:
    targets = framework_targets(framework, layout, active_shards)
    aggregate = build_target(framework, layout)
    for target in [*targets, aggregate]:
        for path in (executable_path(build_dir, target), build_dir / "CMakeFiles" / f"{target}.dir"):
            if path.is_dir():
                shutil.rmtree(path)
            elif path.exists():
                path.unlink()

    if framework != "gentest":
        return

    # CMake places the PCH driver and wrapper beside its compiled outputs.
    # Preserve only these configure-time sources when cleaning the object library.
    bodies = build_dir / "CMakeFiles" / "gentest_scale_bodies.dir"
    if bodies.is_dir():
        inputs = {path: path.read_bytes() for path in bodies.glob("cmake_pch.*") if path.suffix in (".hxx", ".cxx")}
        shutil.rmtree(bodies)
        bodies.mkdir()
        for path, contents in inputs.items():
            path.write_bytes(contents)

    generated_dirs = [build_dir / "gentest_generated"]
    generated_dirs.extend(build_dir / f"gentest_generated_{shard:03d}" for shard in range(active_shards))
    for generated_dir in generated_dirs:
        if not generated_dir.exists():
            continue
        for pattern in (
            "*.gentest.h",
            "*.header_registration.gentest.cpp",
            "*_mock_impl*.hpp",
            "*_mock_registry*.hpp",
            "*.artifact_manifest.json",
            "*.artifact_manifest.validated",
        ):
            for path in generated_dir.glob(pattern):
                path.unlink()


def ninja_log_line_count(ninja_log: Path) -> int:
    if not ninja_log.exists():
        return 0
    with ninja_log.open("r", encoding="utf-8") as f:
        return sum(1 for _ in f)


def output_basename(output: str) -> str:
    return Path(output).name


def output_is_link(output: str, prefix: str) -> bool:
    name = output_basename(output)
    if os.name == "nt" and name.endswith(".exe"):
        name = name[:-4]
    return name == prefix or name.startswith(f"{prefix}_")


def classify_outputs(outputs: list[str]) -> str:
    if any(output.endswith(".artifact_manifest.validated") for output in outputs):
        return "gentest_manifest_validation"
    if any(output.endswith(".gentest.h") or output.endswith(".gentest.cpp") for output in outputs):
        return "gentest_codegen"
    if any("gentest_scale_bodies.dir" in output for output in outputs):
        # MSVC records the PCH driver's object file as the Ninja output.
        if any(output.endswith((".pch", ".gch", "/cmake_pch.cxx.obj", "\\cmake_pch.cxx.obj")) for output in outputs):
            return "gentest_pch"
        if any(output.endswith((".o", ".obj")) for output in outputs):
            return "gentest_body_compile"
    for framework, prefix in TARGET_PREFIXES.items():
        if any(output.endswith((".o", ".obj")) and prefix in output for output in outputs):
            return f"{framework}_tu_compile"
        if any(output_is_link(output, prefix) for output in outputs):
            return f"{framework}_link"
    return "other"


def summarize_ninja_log(build_dir: Path, skip_lines: int = 0) -> dict[str, object]:
    ninja_log = build_dir / ".ninja_log"
    summary: dict[str, object] = {"wall_s": 0.0, "categories": {}, "top_edges": []}
    if not ninja_log.exists():
        return summary

    edges: dict[tuple[int, int, str], list[str]] = {}
    for line in ninja_log.read_text(encoding="utf-8").splitlines()[skip_lines:]:
        if not line or line.startswith("#"):
            continue
        fields = line.split("\t")
        if len(fields) < 5:
            continue
        try:
            start_ms = int(fields[0])
            end_ms = int(fields[1])
        except ValueError:
            continue
        edges.setdefault((start_ms, end_ms, fields[4]), []).append(fields[3])

    categories: dict[str, dict[str, float | int]] = {}
    wall_ms = 0
    top_edges: list[dict[str, object]] = []
    for key, outputs in edges.items():
        start_ms, end_ms, _ = key
        wall_ms = max(wall_ms, end_ms)
        duration_s = (end_ms - start_ms) / 1000.0
        category = classify_outputs(outputs)
        item = categories.setdefault(category, {"count": 0, "summed_edge_s": 0.0, "max_edge_s": 0.0})
        item["count"] = int(item["count"]) + 1
        item["summed_edge_s"] = float(item["summed_edge_s"]) + duration_s
        item["max_edge_s"] = max(float(item["max_edge_s"]), duration_s)
        top_edges.append({"category": category, "duration_s": duration_s, "output": outputs[0]})

    summary["wall_s"] = wall_ms / 1000.0
    summary["categories"] = categories
    summary["top_edges"] = sorted(top_edges, key=lambda edge: float(edge["duration_s"]), reverse=True)[:10]
    return summary


def check_pch_edges(categories: dict, scenario: str, shards: int) -> None:
    expected = {
        "gentest_pch": int(scenario == "clean"),
        "gentest_body_compile": shards if scenario == "clean" else int(scenario != "noop"),
    }
    for category, count in expected.items():
        actual = categories.get(category, {}).get("count", 0)
        if actual != count:
            raise RuntimeError(f"{scenario}: expected {count} {category} edges, got {actual}")


def check_extra_build(framework: str, scenario: str, layout: str, shards: int, categories: dict) -> None:
    # A runner rebuild would charge setup work to the measured consumer build.
    clean = scenario == "clean"
    expected = {
        f"{framework}_tu_compile": shards if clean else 1,
        f"{framework}_link": shards if clean and layout == "multi-binary" else 1,
    }
    for key, count in expected.items():
        actual = categories.get(key, {}).get("count", 0)
        if actual != count:
            raise RuntimeError(f"{scenario}: expected {count} {key} edges, got {actual}")


def time_framework(
    root: Path,
    build_dir: Path,
    framework: str,
    layout: str,
    scenario: str,
    jobs: int,
    env: dict[str, str],
    sample: int,
    pch_shards: int = 0,
) -> dict[str, object]:
    ninja_log = build_dir / ".ninja_log"
    start_lines = ninja_log_line_count(ninja_log)
    target = build_target(framework, layout)
    log(f"[layout-scale] Starting {target} {scenario} sample {sample}")
    cmd = ["cmake", "--build", str(build_dir), "--target", target, "-j", str(jobs)]
    start = time.perf_counter()
    proc = subprocess.run(cmd, cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    elapsed = time.perf_counter() - start
    if proc.returncode != 0:
        print(proc.stdout[-6000:], file=sys.stderr)
        raise subprocess.CalledProcessError(proc.returncode, cmd, output=proc.stdout)
    profile = summarize_ninja_log(build_dir, start_lines)
    categories = profile["categories"]
    if scenario == "noop" and categories:
        log(f"[layout-scale] WARNING: unchanged {target} sample {sample} ran Ninja edges: {', '.join(categories)}")
    required = {f"{framework}_tu_compile", f"{framework}_link"}
    if pch_shards:
        check_pch_edges(categories, scenario, pch_shards)
        if scenario == "body":
            required.remove("gentest_tu_compile")
    if framework == "gentest" and scenario in ("clean", "declaration"):
        required.add("gentest_codegen")
    if scenario != "noop" and not required.issubset(categories):
        raise RuntimeError(f"Missing Ninja edges for {target} {scenario}: {required.difference(categories)}. {proc.stdout}")
    return {"elapsed_s": elapsed, "ninja_log": profile}


def verify_scale(build_dir: Path, framework: str, layout: str, ranges: list[range], env: dict[str, str], renamed: bool) -> None:
    targets = framework_targets(framework, layout, len(ranges))
    expected = []
    for shard, indices in enumerate(ranges):
        prefix = {
            "gentest": f"scale/shard_{shard:03d}/case/",
            "gtest": f"ScaleShard{shard:03d}.Case",
            "doctest": "case/",
            "catch2": "case/",
            "boost_ut": "case/",
        }[framework]
        for idx in indices:
            suffix = "Edited" if renamed and idx == 0 else ""
            expected.append((f"{prefix}{idx:06d}{suffix}", False))
        if layout == "multi-binary" or shard == len(ranges) - 1:
            target = targets[shard] if layout == "multi-binary" else targets[0]
            check_inventory(target, expected, run_inventory(executable_path(build_dir, target), framework, env))
            expected = []


def edit_case(source_dir: Path, framework: str, declarations: bool, scenario: str) -> None:
    path = source_dir / f"{framework}_cases_000.cpp"
    if framework == "gentest" and (scenario == "declaration" or not declarations):
        path = path.with_suffix(".hpp")
    if scenario == "body":
        before, after = {
            "boost_ut": ("eq(0, 0)", "eq(42, 42)"),
            "catch2": ("CHECK(0 == 0)", "CHECK(42 == 42)"),
        }.get(framework, ("_EQ(0, 0)", "_EQ(42, 42)"))
    else:
        before = "Case000000" if framework == "gtest" else "case/000000"
        after = before + "Edited"
    text = path.read_text(encoding="utf-8")
    if text.count(before) != 1:
        raise ValueError(f"Expected one occurrence of {before} in {path}")
    path.write_text(text.replace(before, after), encoding="utf-8")


def summarize_samples(samples: list[dict], framework: str) -> dict:
    times = [sample["elapsed_s"] for sample in samples]
    profiles = [sample["ninja_log"] for sample in samples]
    # Sum per sample before taking the median when bodies use an object library.
    compile_categories = (f"{framework}_tu_compile", f"{framework}_body_compile")
    compile_times = [
        sum(profile["categories"].get(key, {}).get("summed_edge_s", 0.0) for key in compile_categories)
        for profile in profiles
    ]
    summary = {
        "samples_s": times,
        "median_s": median(times),
        "tu_compile_s": median(compile_times),
        "link_s": median_category(profiles, f"{framework}_link"),
        "edge_counts": [
            {name: data["count"] for name, data in profile["categories"].items()} for profile in profiles
        ],
    }
    if framework == "gentest":
        summary["pch_s"] = median_category(profiles, "gentest_pch")
        summary["codegen_s"] = median_category(profiles, "gentest_codegen")
        summary["manifest_validation_s"] = median_category(profiles, "gentest_manifest_validation")
    return summary


def default_output(root: Path, layout: str, shards: int) -> Path:
    return root / "build" / "bench-case-layout-scale" / f"{layout}-shards-{shards}" / f"case_scale_{layout}_shards_{shards}.json"


def print_summary(result: dict[str, object]) -> None:
    results = result["results"]
    fits = result["fits"]
    assert isinstance(results, list)
    assert isinstance(fits, dict)
    extra_versions = result.get("extra_versions", {})
    assert isinstance(extra_versions, dict)
    frameworks = (*DEFAULT_FRAMEWORKS, *extra_versions)
    gentest_fit = fits["gentest"]
    gtest_fit = fits["gtest"]
    doctest_fit = fits["doctest"]
    assert isinstance(gentest_fit, dict)
    assert isinstance(gtest_fit, dict)
    assert isinstance(doctest_fit, dict)

    print("\n=== Layout Scale Summary ===")
    print(f"Commit: {result['sha']}")
    print(f"Layout: {result['layout']}, requested shards: {result['shards']}")
    print(f"Gentest: {result['gentest_layout']}, {result['gentest_header']}, codegen jobs: {result['codegen_jobs']}")
    if result["gentest_pch"]:
        print("Private PCH enabled for gentest bodies only. Compare against gentest without --gentest-pch.")
    print(f"Requested incremental codegen: {result['codegen_incremental_requested'] or 'package default'}")
    print(f"Counts: {', '.join(str(c) for c in result['counts'])}")
    print(f"Samples: {result['samples']}, jobs: {result['jobs']}, build type: {result['build_type']}")
    print()
    print(f"doctest: {result['doctest_repository']} @ {result['doctest_tag']}")
    print()
    print(
        f"{'N':>6} | {'shards':>6} | incremental | {'gentest':>8} | {'codegen':>8} | {'gentest TU':>10} | "
        f"{'gtest':>8} | {'doctest':>8} | {'d/gtest':>8} | {'d/doctest':>9}"
    )
    print("-" * 121)
    for entry in results:
        assert isinstance(entry, dict)
        gentest = entry["gentest"]
        gtest = entry["gtest"]
        doctest = entry["doctest"]
        assert isinstance(gentest, dict)
        assert isinstance(gtest, dict)
        assert isinstance(doctest, dict)
        print(
            f"{int(entry['count']):>6} | {int(entry['active_shards']):>6} | {entry['codegen_incremental_effective']:>11} | "
            f"{float(gentest['median_s']):>8.3f} | {float(gentest['codegen_s']):>8.3f} | "
            f"{float(gentest['tu_compile_s']):>10.3f} | {float(gtest['median_s']):>8.3f} | "
            f"{float(doctest['median_s']):>8.3f} | {float(entry['delta_s']):>+8.3f} | "
            f"{float(entry['doctest_delta_s']):>+9.3f}"
        )
        for name, version in extra_versions.items():
            print(f"  {name} {version} clean={entry[name]['median_s']:.3f}s")
        if result["gentest_pch"]:
            print(f"  gentest PCH creation={gentest['pch_s']:.3f}s")
        if result["edits"]:
            for scenario in ("noop", "body", "declaration"):
                medians = " ".join(f"{key}={entry[key][scenario]['median_s']:.3f}s" for key in frameworks)
                print(f"  {scenario:<11} {medians}")
    if len(results) < 2:
        return
    print()
    print(
        "Linear fit: "
        f"gentest={float(gentest_fit['intercept_s']):.3f}s + {float(gentest_fit['slope_s_per_case']) * 1000.0:.4f}ms/case*N; "
        f"gtest={float(gtest_fit['intercept_s']):.3f}s + {float(gtest_fit['slope_s_per_case']) * 1000.0:.4f}ms/case*N; "
        f"doctest={float(doctest_fit['intercept_s']):.3f}s + {float(doctest_fit['slope_s_per_case']) * 1000.0:.4f}ms/case*N"
    )
    crossover = fits.get("crossover_cases")
    doctest_crossover = fits.get("doctest_crossover_cases")
    if isinstance(crossover, (float, int)) and crossover >= 0:
        print(f"Predicted gentest-vs-GoogleTest crossover: ~{crossover:.0f} cases")
    else:
        print("No positive gentest-vs-GoogleTest crossover predicted by this fit.")
    if isinstance(doctest_crossover, (float, int)) and doctest_crossover >= 0:
        print(f"Predicted gentest-vs-doctest crossover: ~{doctest_crossover:.0f} cases")
    else:
        print("No positive gentest-vs-doctest crossover predicted by this fit.")


def argument_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--layout", choices=["multi-tu", "multi-binary"], required=True)
    ap.add_argument("--extra-frameworks", choices=tuple(EXTRA_LIBRARIES), nargs="+", default=[],
                    help="Include additional installed CMake packages in the comparison")
    ap.add_argument("--edits", action="store_true", help="Also time unchanged builds, a body edit and a case rename")
    provider = ap.add_mutually_exclusive_group()
    provider.add_argument("--from-source", action="store_true", help="Build gentest from the current checkout before timing")
    provider.add_argument("--gentest-prefix", type=Path, help="Use an installed gentest package and generator")
    ap.add_argument("--gentest-layout", choices=["inline", "declarations", "header-only"], default="inline")
    ap.add_argument("--gentest-pch", action="store_true", help="Precompile the gentest header for multi-tu declaration bodies")
    ap.add_argument("--gentest-header", choices=["assertions.h", "test.h", "runner.h"], default="test.h")
    ap.add_argument("--codegen-incremental", choices=["ON", "OFF"], help="Override the package incremental codegen setting")
    ap.add_argument("--codegen-jobs", type=int, default=1, help="Workers per generator process (0 for auto)")
    ap.add_argument("--shards", type=int, default=8, help="Maximum test TUs or binaries to split each count over")
    ap.add_argument("--counts", default="1,10,50,100,250,500,1000", help="Comma-separated total case counts")
    ap.add_argument("--samples", type=int, default=3)
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 1)
    ap.add_argument("--build-type", default="Release")
    ap.add_argument("--output", default=None)
    ap.add_argument("--ccache", choices=["off", "on"], default="off")
    ap.add_argument("--skip-run", action="store_true")
    ap.add_argument("--doctest-repository", default=DEFAULT_DOCTEST_REPOSITORY, help="doctest Git repository used by the scale harness")
    ap.add_argument("--doctest-tag", default=DEFAULT_DOCTEST_TAG, help="doctest commit, tag, or branch used by the scale harness")
    return ap


def main() -> int:
    ap = argument_parser()
    args = ap.parse_args()
    if not args.from_source and not args.gentest_prefix:
        if not os.environ.get("GENTEST_PREFIX"):
            ap.error("set GENTEST_PREFIX, pass --gentest-prefix, or select --from-source")
        args.gentest_prefix = Path(os.environ["GENTEST_PREFIX"])

    if args.samples < 1:
        print("error: --samples must be at least 1", file=sys.stderr)
        return 2
    if args.jobs < 1:
        print("error: --jobs must be at least 1", file=sys.stderr)
        return 2
    if args.shards < 1:
        print("error: --shards must be at least 1", file=sys.stderr)
        return 2

    if args.gentest_pch and (args.layout != "multi-tu" or args.gentest_layout != "declarations"):
        ap.error("--gentest-pch requires --layout multi-tu --gentest-layout declarations")
    if args.codegen_jobs < 0:
        ap.error("--codegen-jobs must be non-negative")
    extras = tuple(dict.fromkeys(args.extra_frameworks))
    frameworks = (*DEFAULT_FRAMEWORKS, *extras)
    counts = parse_counts(args.counts)
    root = repo_root()
    env = os.environ.copy()
    if args.ccache == "off":
        env["CCACHE_DISABLE"] = "1"

    build_root = root / "build" / "bench-case-layout-scale" / f"{args.layout}-shards-{args.shards}"
    tool_build = build_root / "tool"
    source_root = build_root / "sources"
    output = Path(args.output) if args.output else default_output(root, args.layout, args.shards)
    if not output.is_absolute():
        output = root / output
    output.parent.mkdir(parents=True, exist_ok=True)

    sha = git(root, "rev-parse", "HEAD")
    if args.gentest_prefix:
        args.gentest_prefix = args.gentest_prefix.resolve()
        codegen_exe = executable_path(args.gentest_prefix / "bin", "gentest_codegen")
        if not codegen_exe.is_file():
            ap.error(f"Missing generator at {codegen_exe}")
    else:
        codegen_exe = configure_and_build_codegen(root, tool_build, args.build_type, args.jobs, env)
    declarations = args.gentest_layout == "declarations"

    results: list[dict[str, object]] = []
    for count in counts:
        log(f"[layout-scale] Preparing layout={args.layout} count={count}")
        source_dir = source_root / f"n_{count}"
        build_dir = build_root / f"build_n_{count}"
        active_shards = write_scale_project(
            source_dir, root, count, args.layout, args.shards, args.doctest_repository, args.doctest_tag,
            args.gentest_layout, args.gentest_header, args.gentest_pch, extras,
        )
        run(
            [
                "cmake",
                "-S",
                str(source_dir),
                "-B",
                str(build_dir),
                *cmake_common_args(args.build_type),
                f"-DFETCHCONTENT_BASE_DIR={build_root / '_deps'}",
                "-Ugentest_DIR",
                f"-DGENTEST_SCALE_PREFIX={args.gentest_prefix or ''}",
                f"-DGENTEST_CODEGEN_JOBS={args.codegen_jobs}",
                f"-DGENTEST_CODEGEN_INCREMENTAL={args.codegen_incremental}" if args.codegen_incremental else "-UGENTEST_CODEGEN_INCREMENTAL",
                f"-DGENTEST_CODEGEN_EXECUTABLE={codegen_exe}",
            ],
            cwd=root,
            env=env,
        )
        if not args.gentest_prefix:
            run(["cmake", "--build", str(build_dir), "--target", "gentest_main", "-j", str(args.jobs)], cwd=root, env=env)
        run(["cmake", "--build", str(build_dir), "--target", "doctest_scale_main", "-j", str(args.jobs)], cwd=root, env=env)

        for framework in frameworks:
            run(["cmake", "--build", str(build_dir), "--target", build_target(framework, args.layout), "-j", str(args.jobs)], cwd=root, env=env)
        commands = run(["ninja", "-t", "commands", build_target("gentest", args.layout)], cwd=build_dir, env=env, capture=True)
        effective = incremental_mode(commands.stdout, len(framework_targets("gentest", args.layout, active_shards)), build_dir)
        if args.codegen_incremental and args.codegen_incremental != effective:
            log(
                f"[layout-scale] WARNING: n={count} requested incremental codegen {args.codegen_incremental}, "
                f"effective {effective}. Check package support and the number of inputs per target."
            )

        ranges = shard_ranges(count, args.shards)
        scenarios = ["clean", "noop", "body", "declaration"] if args.edits else ["clean"]
        order = list(frameworks)
        samples = {framework: {scenario: [] for scenario in scenarios} for framework in order}
        for sample in range(1, args.samples + 1):
            # Avoid Ninja compacting its log in the middle of a measured build.
            run(["ninja", "-t", "recompact"], cwd=build_dir, env=env, capture=True)
            for framework in order:
                clean_framework_outputs(build_dir, framework, args.layout, active_shards)
                for scenario in scenarios:
                    if scenario in ("body", "declaration"):
                        edit_case(source_dir, framework, declarations, scenario)
                    timed = time_framework(
                        root, build_dir, framework, args.layout, scenario, args.jobs, env, sample,
                        pch_shards=active_shards if framework == "gentest" and args.gentest_pch else 0,
                    )
                    if framework in EXTRA_LIBRARIES and scenario != "noop":
                        check_extra_build(framework, scenario, args.layout, active_shards, timed["ninja_log"]["categories"])
                    samples[framework][scenario].append(timed)
                    if not args.skip_run and scenario != "noop":
                        verify_scale(build_dir, framework, args.layout, ranges, env, scenario == "declaration")
            # Rotate the first framework to spread warm-cache effects across samples.
            order = order[1:] + order[:1]
            if args.edits and sample < args.samples:
                write_case_sources(source_dir, ranges[:1], args.gentest_layout, args.gentest_header, extras)

        entry = {
            "count": count,
            "layout": args.layout,
            "requested_shards": args.shards,
            "active_shards": active_shards,
            "codegen_incremental_effective": effective,
            "cases_per_shard": [len(item) for item in ranges],
        }
        for framework, measurements in samples.items():
            summary = summarize_samples(measurements["clean"], framework)
            for scenario in scenarios[1:]:
                summary[scenario] = summarize_samples(measurements[scenario], framework)
            entry[framework] = summary
        gentest = entry["gentest"]
        gtest = entry["gtest"]
        doctest = entry["doctest"]
        assert isinstance(gentest, dict)
        assert isinstance(gtest, dict)
        assert isinstance(doctest, dict)
        delta = float(gentest["median_s"]) - float(gtest["median_s"])
        doctest_delta = float(gentest["median_s"]) - float(doctest["median_s"])
        entry["delta_s"] = delta
        entry["delta_pct"] = (delta / float(gtest["median_s"]) * 100.0) if float(gtest["median_s"]) else 0.0
        entry["doctest_delta_s"] = doctest_delta
        entry["doctest_delta_pct"] = (doctest_delta / float(doctest["median_s"]) * 100.0) if float(doctest["median_s"]) else 0.0
        results.append(entry)

        print(
            f"[layout-scale] layout={args.layout} n={count:<5} shards={active_shards:<2} incremental={effective} "
            f"gentest={float(gentest['median_s']):.3f}s "
            f"(codegen={float(gentest['codegen_s']):.3f}s, tu={float(gentest['tu_compile_s']):.3f}s) "
            f"gtest={float(gtest['median_s']):.3f}s (tu={float(gtest['tu_compile_s']):.3f}s) "
            f"doctest={float(doctest['median_s']):.3f}s (tu={float(doctest['tu_compile_s']):.3f}s) "
            f"delta_gtest={float(entry['delta_s']):+.3f}s delta_doctest={float(entry['doctest_delta_s']):+.3f}s"
        )

    gentest_points = [(float(entry["count"]), float(entry["gentest"]["median_s"])) for entry in results]  # type: ignore[index]
    gtest_points = [(float(entry["count"]), float(entry["gtest"]["median_s"])) for entry in results]  # type: ignore[index]
    doctest_points = [(float(entry["count"]), float(entry["doctest"]["median_s"])) for entry in results]  # type: ignore[index]
    gentest_fit = linear_fit(gentest_points)
    gtest_fit = linear_fit(gtest_points)
    doctest_fit = linear_fit(doctest_points)

    slope_diff = gtest_fit["slope_s_per_case"] - gentest_fit["slope_s_per_case"]
    intercept_diff = gentest_fit["intercept_s"] - gtest_fit["intercept_s"]
    crossover_cases = None
    if slope_diff > 0:
        crossover_cases = intercept_diff / slope_diff

    doctest_slope_diff = doctest_fit["slope_s_per_case"] - gentest_fit["slope_s_per_case"]
    doctest_intercept_diff = gentest_fit["intercept_s"] - doctest_fit["intercept_s"]
    doctest_crossover_cases = None
    if doctest_slope_diff > 0:
        doctest_crossover_cases = doctest_intercept_diff / doctest_slope_diff

    compiler, version, gtest_version = (build_dir / "versions.txt").read_text(encoding="utf-8").splitlines()
    result: dict[str, object] = {
        "sha": sha,
        "layout": args.layout,
        "shards": args.shards,
        "build_type": args.build_type,
        "jobs": args.jobs,
        "gentest_prefix": str(args.gentest_prefix) if args.gentest_prefix else None,
        "gentest_layout": args.gentest_layout,
        "gentest_header": args.gentest_header,
        "gentest_pch": args.gentest_pch,
        "codegen_jobs": args.codegen_jobs,
        "codegen_incremental_requested": args.codegen_incremental,
        "edits": args.edits,
        "verified": not args.skip_run,
        "codegen_sha256": hashlib.sha256(codegen_exe.read_bytes()).hexdigest(),
        "doctest_sha": git(build_root / "_deps" / "doctest_scale-src", "rev-parse", "HEAD"),
        "gtest_version": gtest_version,
        "extra_versions": {name: (build_dir / f"{name}.version").read_text(encoding="utf-8") for name in extras},
        "cxx_compiler": compiler,
        "cxx_version": version,
        "samples": args.samples,
        "ccache": args.ccache,
        "doctest_repository": args.doctest_repository,
        "doctest_tag": args.doctest_tag,
        "counts": counts,
        "results": results,
        "fits": {
            "gentest": gentest_fit,
            "gtest": gtest_fit,
            "doctest": doctest_fit,
            "crossover_cases": crossover_cases,
            "doctest_crossover_cases": doctest_crossover_cases,
        },
    }
    output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    log(f"[layout-scale] Wrote {output}")
    print_summary(result)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
