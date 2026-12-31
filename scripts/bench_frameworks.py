#!/usr/bin/env python3
"""Compare C++23 header and named-module consumers using the same test bodies."""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import shutil
import statistics
import tempfile
import time

import bench_case_layout_scale as scale
import bench_mixed_suite as mixed
from bench_developer_cycle import new_ninja_lines, ninja_actions, read_ninja_log, replace_once
from bench_module_registration import registration_plan, run, verify_registration_imports, verify_registration_outputs

PROJECT = Path(__file__).parent / "bench_workloads/frameworks"
VARIANTS = (*mixed.FRAMEWORKS, "gentest-modules", "boost_ut-modules")
STEPS = ("clean", "noop", "body", "add")


def without_includes(text: str) -> str:
    return "\n".join(line for line in text.splitlines() if not line.startswith(("#include", "#pragma once"))) + "\n"


def use_modules(src: Path, framework: str, workload: str) -> None:
    # Keep the exact assertions and row markers from the header comparison.
    common = basket = ""
    if workload == "mixed":
        basket = without_includes((src / "basket.hpp").read_text())
        common = without_includes((src / "common.hpp").read_text())

    if framework == "boost_ut":
        main = src / "boost_ut_main.cpp"
        main.write_text("import boost.ut;\n" + without_includes(main.read_text()))

    for body in sorted(src.glob(f"{framework}_cases_*.cpp")):
        tests = without_includes(body.read_text())
        if framework == "boost_ut":
            # Boost.UT re-exports std. The marker helper also needs the stderr macro.
            prefix = "#include <cstdio>\n" if common else ""
            body.write_text(prefix + "import boost.ut;\n" + basket + common + tests)
            continue

        name = "orders" + body.stem.split("_")[-1]
        header = body.with_suffix(".hpp")
        declarations = without_includes(header.read_text()).replace("\nnamespace ", "\nexport namespace ")
        if basket:
            # Give each exported namespace its own fixture, avoiding duplicate module ownership.
            declarations = "\n".join(line + "\n" + basket if line.startswith("export namespace ") else line
                                     for line in declarations.splitlines()) + "\n"
        body.with_suffix(".cppm").write_text(f"export module {name};\nimport gentest;\n" + declarations)
        prefix = "module;\n#include <cstdio>\n" if common else ""
        body.write_text(prefix + f"module {name};\nimport gentest;\nimport std;\n" + common + tests)


def generate(src: Path, variant: str, workload: str, args: argparse.Namespace) -> None:
    if workload == "mixed":
        mixed.write_sources(src, args.shards, args.groups_per_file)
    else:
        src.mkdir()
        scale.write_doctest_support(src, mixed.DOCTEST_TAG)
        ranges = scale.shard_ranges(args.count, args.shards)
        scale.write_case_sources(src, ranges, "declarations", "assertions.h", tuple(scale.EXTRA_LIBRARIES))
    if variant.removesuffix("-modules") == "boost_ut":
        scale.write_boost_ut_main(src)
    if variant.endswith("-modules"):
        use_modules(src, variant.removesuffix("-modules"), workload)
    shutil.copyfile(PROJECT / "CMakeLists.txt", src / "CMakeLists.txt")


def add_case(src: Path, variant: str, workload: str, count: int) -> None:
    # Insert into an existing suite without redistributing cases or reverting the body edit.
    framework = variant.removesuffix("-modules")
    body = src / f"{framework}_cases_000.cpp"
    if workload == "mixed":
        value = 42
        namespace = "orders_000"
        name = "orders_000/equality"
        gtest = "Orders_000, equality"
        function = "equality"
        declaration = "[[gentest::test]]"
        marker = ' record("orders_000", "equality");'
    else:
        value = count
        namespace = "scale::shard_000"
        name = f"case/{count:06d}"
        gtest = f"ScaleShard000, Case{count:06d}"
        function = f"case_{count:06d}"
        declaration = f'[[using gentest: test("{name}")]]'
        marker = ""

    end = f"}} // namespace {namespace}"
    if framework == "gentest":
        header = body.with_suffix(".cppm" if variant.endswith("-modules") else ".hpp")
        replace_once(header, end, f"{declaration} void {function}();\n{end}")
        check = "gentest::expect_eq" if workload == "mixed" else "EXPECT_EQ"
        case = f"void {function}() {{ {check}({value}, {value});{marker} }}"
    elif framework == "gtest":
        case = f"TEST({gtest}) {{ EXPECT_EQ({value}, {value});{marker} }}"
    elif framework == "boost_ut":
        end = "};\n\n" + end if workload == "mixed" else "};"
        case = f'    "{name}"_test = [] {{ expect(eq({value}, {value}));{marker} }};'
    else:
        check = f"CHECK_EQ({value}, {value})" if framework == "doctest" else f"CHECK({value} == {value})"
        case = f'TEST_CASE("{name}") {{ {check};{marker} }}'

    # The simple Catch2 source has no enclosing namespace or suite.
    if framework == "catch2" and workload == "simple":
        with body.open("a", encoding="utf-8") as file:
            file.write(case + "\n")
    else:
        replace_once(body, "\n" + end, f"\n{case}\n{end}")


def account(actions: list[dict], variant: str, step: str, shards: int, mode: str = "headers") -> None:
    framework = variant.removesuffix("-modules")
    outputs = [name for edge in actions for name in edge["outputs"]]
    objects = [Path(name).name for name in outputs if name.endswith(".o")]
    modules = [name for name in outputs if name.endswith((".bmi", ".pcm"))]
    generated = any(name.endswith(".gentest.cpp") for name in outputs)
    if step == "noop":
        if actions:
            raise RuntimeError(f"Unexpected rebuild: {outputs}")
        return
    if f"{framework}_scale" not in outputs:
        raise RuntimeError("Missing executable link")
    if step == "add" and framework == "gentest":
        # One generator edge can list every shard, even when only some wrappers recompile.
        kind = "registration" if variant.endswith("-modules") else "header_registration"
        wrappers = [f"tu_{i:04}_gentest_cases_{i:03}.{kind}.gentest.cpp" for i in range(shards)]
        emitted = {Path(name).name for name in outputs if name.endswith(".gentest.cpp")}
        compiled = [name.removesuffix(".o") for name in objects if name.endswith(".gentest.cpp.o")]
        if wrappers[0] not in compiled or not set(compiled) <= emitted <= set(wrappers):
            raise RuntimeError(f"Unexpected registration after adding a test: {outputs}")

        expected = ["gentest_cases_000.cpp.o", *(name + ".o" for name in set(compiled))]
        if variant.endswith("-modules"):
            expected.extend(("gentest_cases_000.cppm.o", "orders000.pcm"))
        if sorted(objects + [Path(name).name for name in modules]) != sorted(expected):
            raise RuntimeError(f"Unexpected compilation after adding a test: {outputs}")
        return
    if step in ("body", "add"):
        if objects != [f"{framework}_cases_000.cpp.o"] or modules or generated:
            raise RuntimeError(f"Unexpected {step} rebuild: {outputs}")
        return

    bodies = sorted(name for name in objects if name.startswith(f"{framework}_cases_") and name.endswith(".cpp.o"))
    if bodies != sorted(f"{framework}_cases_{i:03}.cpp.o" for i in range(shards)):
        raise RuntimeError(f"Missing test bodies: {objects}")
    registrations = sum(name.endswith(".gentest.cpp.o") for name in objects)
    if registrations != (shards if framework == "gentest" else 0) or generated != (framework == "gentest"):
        raise RuntimeError(f"Unexpected registration: {objects}")
    expected = set(bodies)
    if framework == "boost_ut":
        expected.add("boost_ut_main.cpp.o")
    if variant.endswith("-modules"):
        if sum("@cmake_cxx_std" in name for name in modules) != 1:
            raise RuntimeError(f"Expected one standard library module: {modules}")
        if framework == "gentest":
            if sum("gentest__gentest@" in name for name in modules) != 1:
                raise RuntimeError(f"Expected one gentest module: {modules}")
            verify_registration_outputs(outputs, mode)
            if mode == "private":
                expected.add("registration.cppm.o")

            if "gentest_import.cpp.o" in objects:
                expected.update(("gentest_import.cpp.o", "gentest_import_std.cpp.o"))
            expected.update(f"gentest_cases_{i:03}.cppm.o" for i in range(shards))
        else:
            expected.add("ut.cppm.o")
    elif modules:
        raise RuntimeError(f"Unexpected modules: {modules}")
    other = [name for name in objects if not name.endswith(".gentest.cpp.o")]
    if sorted(other) != sorted(expected):
        raise RuntimeError(f"Unexpected clean compilation: {objects}")


def measure(root: Path, variant: str, workload: str, args: argparse.Namespace, settings: dict) -> dict:
    src, build = root / "src", root / "build"
    framework = variant.removesuffix("-modules")
    generate(src, variant, workload, args)
    command = ["cmake", "-S", str(src), "-B", str(build), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
               "-DCMAKE_CXX_COMPILER_LAUNCHER=", f"-DFRAMEWORK={framework}",
               "-DMODULES=" + ("ON" if variant.endswith("-modules") else "OFF")]
    if framework == "gentest":
        command.extend([f"-DCMAKE_PREFIX_PATH={args.gentest_prefix}",
                        f"-DGENTEST_PREFIX={args.gentest_prefix}", f"-DGENTEST_CODEGEN_JOBS={args.jobs}",
                        f"-DGENTEST_CODEGEN_EXECUTABLE={args.codegen}"])
    run(command)
    config = dict(line.split("=", 1) for line in (build / "settings.txt").read_text().splitlines())
    mode = registration_plan(build, config) if variant == "gentest-modules" else "headers"

    if settings.setdefault(variant, config) != config or not config["version"]:
        raise RuntimeError(f"Missing version or changed build settings for {variant}")
    if any((v["compiler"], v["flags"]) != (config["compiler"], config["flags"]) for v in settings.values()):
        raise RuntimeError("Frameworks must use the same compiler and flags")
    if framework in settings and settings[framework]["version"] != config["version"]:
        raise RuntimeError(f"Header and module versions differ for {framework}")
    ninja = ["ninja", "-C", str(build), f"-j{args.jobs}"]
    if framework == "doctest":
        run([*ninja, "doctest_main"])

    result = {}
    for step in STEPS:
        if step == "body":
            if workload == "mixed":
                body = src / f"{framework}_cases_000.cpp"
                original = body.read_text()
                if original.count("17 + 25") != args.groups_per_file:
                    raise ValueError(f"Unexpected assertion count in {body}")
                body.write_text(original.replace("17 + 25", "25 + 17", 1))
            else:
                scale.edit_case(src, framework, True, "body")
        elif step == "add":
            add_case(src, variant, workload, args.count)

        before = read_ninja_log(build)
        start = time.perf_counter()
        run([*ninja, f"{framework}_scale"])
        result[step] = time.perf_counter() - start
        account(ninja_actions(new_ninja_lines(before, read_ninja_log(build))), variant, step, args.shards, mode)
        if step != "noop":
            if variant == "gentest-modules":
                verify_registration_imports(build, args.shards, mode)
            if workload == "mixed":
                mixed.verify(build, framework, args.shards * args.groups_per_file, added=step == "add")
            else:
                ranges = scale.shard_ranges(args.count, args.shards)
                expected = [[*ranges[0], args.count], *ranges[1:]] if step == "add" else ranges
                scale.verify_scale(build, framework, mixed.LAYOUT, expected, dict(os.environ), False)
    return result


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gentest-prefix", type=Path, required=True)
    parser.add_argument("--codegen", type=Path)
    parser.add_argument("--jobs", type=int, default=8)
    parser.add_argument("--shards", type=int, default=8)
    parser.add_argument("--groups-per-file", type=int, default=3)
    parser.add_argument("--count", type=int, default=5000)
    parser.add_argument("--samples", type=int, default=len(VARIANTS))
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if min(args.shards, args.groups_per_file, args.jobs, args.samples) < 1 or args.count < args.shards:
        parser.error("positive sizes required, with at least one test per shard")
    args.gentest_prefix = args.gentest_prefix.resolve(strict=True)
    args.codegen = (args.codegen or args.gentest_prefix / "bin/gentest_codegen").resolve(strict=True)
    os.environ["CCACHE_DISABLE"] = "1"
    report = dict(jobs=args.jobs, shards=args.shards, count=args.count, groups_per_file=args.groups_per_file,
                  cmake=run(["cmake", "--version"]).splitlines()[0], ninja=run(["ninja", "--version"]).strip(),
                  settings={}, samples=[], median_s={})
    args.output.parent.mkdir(exist_ok=True, parents=True)
    for i in range(args.samples):
        sample = {}
        report["samples"].append(sample)
        for workload in ("mixed", "simple"):
            sample[workload] = {}
            offset = i % len(VARIANTS)
            for variant in VARIANTS[offset:] + VARIANTS[:offset]:
                with tempfile.TemporaryDirectory() as tmp:
                    times = measure(Path(tmp), variant, workload, args, report["settings"])
                sample[workload][variant] = times
                print(i + 1, workload, variant, times, flush=True)
            report["median_s"][workload] = {
                v: {k: statistics.median(s[workload][v][k] for s in report["samples"]) for k in STEPS}
                for v in VARIANTS
            }
            args.output.write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    main()
