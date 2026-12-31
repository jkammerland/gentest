#!/usr/bin/env python3
"""Compare C++20 consumer builds with the same mix of test features."""

from __future__ import annotations

import argparse
import json
import os
import shutil
import statistics
import subprocess
import tempfile
from collections import Counter
from pathlib import Path

import bench_case_layout_scale as scale

WORKLOAD = Path(__file__).resolve().parent / "bench_workloads" / "mixed_suite"
FRAMEWORKS = (*scale.DEFAULT_FRAMEWORKS, *scale.EXTRA_LIBRARIES)
DOCTEST_TAG = "v2.5.3"
LAYOUT = "multi-tu"


def expected_runs(groups: int) -> Counter[str]:
    # Count executed inputs. A generator or subcase can share a registered name.
    expected: Counter[str] = Counter()
    for i in range(groups):
        prefix = f"mixed/orders_{i:03d}/"
        for name in ("addition", "int", "long", "basket", "label", "ordering", "bounds", "contains"):
            expected[prefix + name + "/0"] += 1
        for quantity in (1, 2, 3, 5):
            expected[prefix + f"subtotal/{quantity}"] += 1
    return expected


def check_runs(stderr: str, groups: int, *, added: bool = False) -> None:
    expected = expected_runs(groups)
    if added and expected:
        expected["mixed/orders_000/equality/0"] += 1

    actual = Counter(line for line in stderr.splitlines() if line.startswith("mixed/"))
    if not expected or actual != expected:
        raise RuntimeError(f"Missing executions: {expected - actual}, unexpected: {actual - expected}")


def verify(build: Path, framework: str, groups: int, *, added: bool = False) -> None:
    exe = scale.executable_path(build, scale.build_target(framework, LAYOUT))
    proc = subprocess.run([str(exe)], cwd=build, capture_output=True, text=True)
    if proc.returncode:
        raise RuntimeError(f"{framework} failed ({proc.returncode})\n{proc.stdout}\n{proc.stderr}")
    check_runs(proc.stderr, groups, added=added)


def write_sources(src: Path, shards: int, per_file: int) -> dict[str, list[str]]:
    src.mkdir(parents=True)
    scale.write_doctest_support(src, DOCTEST_TAG)
    for header in ("common.hpp", "basket.hpp"):
        shutil.copyfile(WORKLOAD / header, src / header)

    def expand(template: str, shard: int) -> str:
        text = (WORKLOAD / template).read_text(encoding="utf-8")
        start = shard * per_file
        # Each copy needs distinct namespaces, test names and GoogleTest fixture names.
        return "\n".join(text.replace("_000", f"_{i:03d}") for i in range(start, start + per_file))

    sources = {f: [] for f in FRAMEWORKS}
    for shard in range(shards):
        header = f"gentest_cases_{shard:03d}.hpp"
        (src / header).write_text("#pragma once\n" + expand("gentest.hpp.in", shard), encoding="utf-8")
        for framework in FRAMEWORKS:
            name = f"{framework}_cases_{shard:03d}.cpp"
            sources[framework].append(name)
            includes = f'#include "{header}"\n' if framework == "gentest" else ""
            body = includes + '#include "common.hpp"\n' + expand(framework + ".cpp.in", shard)
            (src / name).write_text(body, encoding="utf-8")

    return sources


def write_project(src: Path, shards: int, per_file: int) -> None:
    sources = write_sources(src, shards, per_file)
    preamble = scale.cmake_preamble(
        Path(__file__).resolve().parents[1], shards * per_file, LAYOUT, "https://github.com/doctest/doctest.git", DOCTEST_TAG
    )
    preamble += 'file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/gentest.version" "${gentest_VERSION}")\n'
    scale.write_multi_tu_cmake(src, True, sources, preamble, None)
    for framework in scale.EXTRA_LIBRARIES:
        scale.add_extra_targets(src, LAYOUT, sources, framework)


def clean(build: Path, framework: str, shards: int) -> None:
    scale.clean_framework_outputs(build, framework, LAYOUT, shards)
    if framework == "gentest":
        cache = build / "gentest_generated" / ".gentest-discovery"
        if cache.exists():
            shutil.rmtree(cache)


def check_actions(framework: str, step: str, shards: int, actions: dict[str, int]) -> None:
    expected = {}
    if step != "noop":
        expected = {f"{framework}_link": 1, f"{framework}_tu_compile": shards if step == "clean" else 1}
    if step == "clean" and framework == "gentest":
        expected.update(gentest_codegen=1, gentest_manifest_validation=1, gentest_tu_compile=2 * shards)
    if actions != expected:
        raise RuntimeError(f"{framework} {step}: expected {expected}, got {actions}")


def measure(src: Path, build: Path, framework: str, sample: int, args: argparse.Namespace, env: dict[str, str]) -> dict:
    clean(build, framework, args.shards)
    source = src / f"{framework}_cases_000.cpp"
    original = source.read_text(encoding="utf-8")
    if original.count("17 + 25") != args.groups_per_file:
        raise ValueError(f"Unexpected number of addition assertions in {source}")
    results = {}
    for step in ("clean", "noop", "body"):
        if step == "body":
            source.write_text(original.replace("17 + 25", "25 + 17", 1), encoding="utf-8")
        timed = scale.time_framework(src, build, framework, LAYOUT, step, args.jobs, env, sample)
        actions = {k: v["count"] for k, v in timed["ninja_log"]["categories"].items()}
        check_actions(framework, step, args.shards, actions)
        if step != "noop":
            verify(build, framework, args.shards * args.groups_per_file)
        results[step] = {"elapsed_s": timed["elapsed_s"], "actions": actions}
    source.write_text(original, encoding="utf-8")
    return results


def benchmark(root: Path, args: argparse.Namespace) -> dict:
    src, build = root / "src", root / "build"
    write_project(src, args.shards, args.groups_per_file)
    env = dict(os.environ, CCACHE_DISABLE="1")
    prefix = args.gentest_prefix.resolve()
    generator = scale.executable_path(prefix / "bin", "gentest_codegen")
    if not generator.is_file():
        raise FileNotFoundError(generator)
    configure = [
        "cmake", "-S", str(src), "-B", str(build), *scale.cmake_common_args("Release"),
        f"-DGENTEST_SCALE_PREFIX={prefix}", f"-DGENTEST_CODEGEN_EXECUTABLE={generator}",
        "-DGENTEST_CODEGEN_JOBS=1", "-DCMAKE_CXX_COMPILER_LAUNCHER=",
    ]
    scale.run(configure, cwd=root, env=env)

    # Build every runner before timing. The clean step preserves their libraries.
    for framework in FRAMEWORKS:
        target = scale.build_target(framework, LAYOUT)
        scale.run(["cmake", "--build", str(build), "--target", target, "-j", str(args.jobs)], cwd=root, env=env)
        verify(build, framework, args.shards * args.groups_per_file)

    samples = []
    order = list(FRAMEWORKS)
    for i in range(args.samples):
        scale.run(["ninja", "-t", "recompact"], cwd=build, env=env, capture=True)
        samples.append({f: measure(src, build, f, i + 1, args, env) for f in order})
        order = order[1:] + order[:1]

    compiler, version, gtest = (build / "versions.txt").read_text(encoding="utf-8").splitlines()
    versions = {
        f: (build / f"{f}.version").read_text(encoding="utf-8")
        for f in ("gentest", *scale.EXTRA_LIBRARIES)
    }
    return {
        "compiler": compiler, "compiler_version": version, "jobs": args.jobs, "shards": args.shards,
        "groups_per_file": args.groups_per_file, "executions": sum(expected_runs(args.shards * args.groups_per_file).values()),
        "versions": dict(versions, gtest=gtest, doctest=DOCTEST_TAG), "samples": samples,
        "median_s": {
            f: {step: statistics.median(sample[f][step]["elapsed_s"] for sample in samples)
                for step in ("clean", "noop", "body")}
            for f in FRAMEWORKS
        },
    }


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gentest-prefix", type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=8)
    parser.add_argument("--shards", type=int, default=8)
    parser.add_argument("--groups-per-file", type=int, default=3)
    parser.add_argument("--samples", type=int, default=5)
    parser.add_argument("--output", type=Path, default=Path("build/mixed-suite.json"))
    args = parser.parse_args()
    if min(args.shards, args.jobs, args.groups_per_file, args.samples) < 1:
        parser.error("jobs, shards, groups per file and samples must be positive")

    with tempfile.TemporaryDirectory(prefix="gentest-mixed-") as tmp:
        result = benchmark(Path(tmp).resolve(), args)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    for framework, times in result["median_s"].items():
        print(f"{framework:10} clean {times['clean']:.3f}s  assertion edit {times['body']:.3f}s")


if __name__ == "__main__":
    main()
