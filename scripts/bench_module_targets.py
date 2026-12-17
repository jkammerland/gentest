#!/usr/bin/env python3
"""Measure C++23 test executables sharing a single Ninja build tree."""

from __future__ import annotations

import argparse
from collections import Counter
import json
import os
from pathlib import Path
import shutil
import statistics
import tempfile
import time

import bench_frameworks as frameworks
import bench_mixed_suite as mixed
from bench_developer_cycle import new_ninja_lines, ninja_actions, read_ninja_log, replace_once
from bench_module_registration import plans_registration_module, run, verify_registration_imports

PROJECT = Path(__file__).parent / "bench_workloads/module_targets"


def generate(src: Path, args: argparse.Namespace, layout: str) -> None:
    src.mkdir()
    shutil.copyfile(PROJECT / "CMakeLists.txt", src / "CMakeLists.txt")

    # Include the same fixture definition inside each exported namespace.
    basket = frameworks.without_includes((mixed.WORKLOAD / "basket.hpp").read_text())
    (src / "basket.inc").write_text(basket)
    for index in range(1, args.targets + 1):
        suite = src / f"suite_{index}"
        frameworks.generate(suite, "gentest-modules", "mixed", args)
        shutil.copyfile(PROJECT / "suite.cmake", suite / "CMakeLists.txt")
        for interface in suite.glob("gentest_cases_*.cppm"):
            text = interface.read_text()
            if text.count(basket) != args.groups_per_file:
                raise ValueError(f"Unexpected fixture layout in {interface}")
            text = text.replace(basket, '#include "../basket.inc"\n')
            if text.count("import gentest;\n") != 1:
                raise ValueError(f"Unexpected imports in {interface}")
            if layout != "full":
                text = text.replace("import gentest;\n", "")
            if layout == "assertions":
                replace_once(interface.with_suffix(".cpp"), "import gentest;", "import gentest.assertions;")
            interface.write_text(text)


def account(outputs: list[str], log: str, step: str, layout: str, targets: list[str], shards: int,
            private_module: bool = False) -> None:
    if step == "noop" and outputs:
        raise RuntimeError(f"Unchanged build did work: {outputs}")
    if "module precompile command for 'gentest'" in log or "module precompile command for 'gentest.assertions'" in log:
        raise RuntimeError("Discovery compiled a private copy of gentest")

    cold = step in ("first", "all")
    providers = [n for n in outputs if n.endswith(".bmi")]
    expected_providers = ["gentest__gentest@", "@cmake_cxx_std@"] if cold else []
    if len(providers) != len(expected_providers) or any(
        sum(key in n for n in providers) != 1 for key in expected_providers
    ):
        raise RuntimeError(f"{step}: unexpected provider builds: {providers}")

    # Check the exact per-suite objects and links, including discovery after
    # a shared fixture edit even if the registration contents stay identical.
    expected = []
    scans = step not in ("noop", "body")
    expected_imports = len(targets) if scans and layout == "full" else 0
    if log.count("using CMake module 'gentest'") != expected_imports:
        raise RuntimeError(f"{step}: expected one shared gentest import per discovery")
    if step == "body":
        expected.extend(("suite_1/gentest_cases_000.cpp.o", "suite_1/gentest_scale"))
    if scans:
        for target in targets:
            expected.append(f"{target}/gentest_scale")
            if private_module and step != "fixture":
                expected.extend((f"{target}/registration.cppm.o", f"{target}/gentest_registration.pcm"))
            if layout == "full" and step != "fixture":
                expected.extend((f"{target}/gentest_import.cpp.o", f"{target}/gentest_import_std.cpp.o"))
            for i in range(shards):
                stem = f"{target}/gentest_cases_{i:03}"
                registration = f"{target}/tu_{i:04}_gentest_cases_{i:03}.registration.gentest.cpp"
                expected.extend((stem + ".cpp.o", stem + ".cppm.o", f"{target}/orders{i:03}.pcm", registration))
                expected.append(registration + ".o")

    actual = [f"{n.split('/')[0]}/{Path(n).name}" for n in outputs
              if not Path(n).is_absolute() and n.endswith((".o", ".pcm", ".registration.gentest.cpp", "/gentest_scale"))]
    missing = Counter(expected) - Counter(actual)
    extra = Counter(actual) - Counter(expected)
    if missing or extra:
        raise RuntimeError(f"{step}: missing {missing}, unexpected {extra}")


def measure(root: Path, args: argparse.Namespace, layout: str, jobs: int, toolchain: dict) -> dict[str, float]:
    src = root / "src"
    generate(src, args, layout)
    suites = [f"suite_{i}" for i in range(1, args.targets + 1)]
    timings = {}
    for tree, steps in (("individual", ("first", "second")), ("together", ("all", "noop", "body", "fixture"))):
        build = root / tree
        run(["cmake", "-S", str(src), "-B", str(build), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
             "-DCMAKE_CXX_COMPILER_LAUNCHER=", f"-DCMAKE_PREFIX_PATH={args.gentest_prefix}",
             f"-DGENTEST_CODEGEN_EXECUTABLE={args.codegen}", f"-DSUITES={args.targets}", f"-DGENTEST_CODEGEN_JOBS={args.codegen_jobs}"])
        private_module = plans_registration_module(build)
        if toolchain.setdefault("private_registration_module", private_module) != private_module:
            raise RuntimeError("Registration strategy changed across builds")
        for line in (build / "settings.txt").read_text().splitlines():
            key, value = line.split("=", 1)
            if toolchain.setdefault(key, value) != value:
                raise RuntimeError(f"Build setting changed across samples: {key}")

        for step in steps:
            targets = {"first": suites[:1], "second": suites[1:2]}.get(step, suites)
            if step == "body":
                body = src / suites[0] / "gentest_cases_000.cpp"
                text = body.read_text()
                if text.count("17 + 25") != args.groups_per_file:
                    raise ValueError(f"Unexpected assertion count in {body}")
                body.write_text(text.replace("17 + 25", "25 + 17", 1))
            if step == "fixture":
                replace_once(src / "basket.inc", "price * quantity", "quantity * price")

            before = read_ninja_log(build)
            start = time.perf_counter()
            log = run(["ninja", "-C", str(build), f"-j{jobs}", *targets],
                      env=dict(os.environ, GENTEST_CODEGEN_LOG_PRECOMPILE="1"))
            timings[step] = time.perf_counter() - start
            actions = ninja_actions(new_ninja_lines(before, read_ninja_log(build)))
            outputs = [name for edge in actions for name in edge["outputs"]]
            account(outputs, log, step, layout, targets, args.shards, private_module)
            if step != "noop":
                for suite in targets:
                    verify_registration_imports(build / suite, args.shards, private_module)
                    mixed.verify(build / suite, "gentest", args.shards * args.groups_per_file)
    return timings


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gentest-prefix", type=Path, required=True)
    parser.add_argument("--codegen", type=Path, required=True)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--jobs", type=int, nargs="+", default=[8, 16])
    parser.add_argument("--codegen-jobs", type=int, default=2)
    parser.add_argument("--targets", type=int, default=10)
    parser.add_argument("--shards", type=int, default=2)
    parser.add_argument("--groups-per-file", type=int, default=3)
    parser.add_argument("--samples", type=int, default=3)
    args = parser.parse_args()
    if os.environ.get("GENTEST_CODEGEN_HOST_CLANG"):
        parser.error("Unset GENTEST_CODEGEN_HOST_CLANG so discovery can use CMake's native module")
    args.gentest_prefix = args.gentest_prefix.resolve(strict=True)
    args.codegen = args.codegen.resolve(strict=True)
    if args.targets < 2 or min(*args.jobs, args.codegen_jobs, args.shards, args.groups_per_file, args.samples) < 1:
        parser.error("Use at least two targets and positive counts")
    report = {"settings": vars(args), "toolchain": {"ninja": run(["ninja", "--version"]).strip()}, "samples_s": {}, "median_s": {}}
    for jobs in args.jobs:
        samples = {layout: [] for layout in ("full", "body", "assertions")}
        for i in range(args.samples):
            order = list(samples)
            offset = i % len(order)
            for layout in order[offset:] + order[:offset]:
                with tempfile.TemporaryDirectory() as tmp:
                    times = measure(Path(tmp), args, layout, jobs, report["toolchain"])
                samples[layout].append(times)
                print(jobs, layout, i + 1, times, flush=True)
        report["samples_s"][jobs] = samples
        report["median_s"][jobs] = {}
        for layout, rows in samples.items():
            medians = {k: statistics.median(row[k] for row in rows) for k in rows[0]}
            report["median_s"][jobs][layout] = medians
            print(jobs, layout, "median", {k: round(v, 3) for k, v in medians.items()})
        if args.output:
            args.output.write_text(json.dumps(report, indent=2, default=str) + "\n")


if __name__ == "__main__":
    main()
