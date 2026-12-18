#!/usr/bin/env python3
"""Compare installed gentest builds with headers, named modules and import std."""

from __future__ import annotations

import argparse
import json
import os
import platform
import re
from pathlib import Path
import shutil
import statistics
import tempfile
import time

from bench_developer_cycle import new_ninja_lines, ninja_actions, read_ninja_log, replace_once
from bench_module_registration import plans_registration_module, run, verify_registration_imports

WORKLOAD = Path(__file__).parent / "bench_workloads/native_suite"
LAYOUTS = ("headers", "modules", "modules-std")
STANDARD = ("algorithm", "array", "coroutine", "numeric", "stdexcept", "string", "vector")


def generate(src: Path, layout: str, groups: int) -> None:
    src.mkdir(parents=True)
    shutil.copy(WORKLOAD / "CMakeLists.txt", src)
    declarations = (WORKLOAD / "declarations.in").read_text()
    definitions = (WORKLOAD / "definitions.in").read_text()
    includes = "".join(f"#include <{name}>\n" for name in STANDARD)

    # Keep case logic identical across layouts. Only the module and include directives vary.
    for i in range(groups):
        name = f"orders{i:03}"
        if layout == "headers":
            interface = '#pragma once\n#include <gentest/runner.h>\n\nnamespace'
            body = f'#include "{name}.hpp"\n#include <gentest/bench_util.h>\n{includes}'
            suffix = ".hpp"
        else:
            interface = f"export module {name};\nimport gentest;\n\nexport namespace"
            prefix = "" if layout == "modules-std" else f"module;\n{includes}\n"
            body = f"{prefix}module {name};\nimport gentest;\nimport gentest.bench_util;\n"
            if layout == "modules-std":
                body += "import std;\n"
            suffix = ".cppm"
        (src / (name + suffix)).write_text(f"{interface} {name} {{\n{declarations}}}\n")
        (src / (name + ".cpp")).write_text(f"{body}\nnamespace {name} {{\n{definitions}}}\n")


def verify_inventory(inventory: list[dict], groups: int, renamed: bool) -> None:
    expected = {}
    for i in range(groups):
        suite = f"orders{i:03}"
        cases = ["average", "bounds", "catalog", "lookup", "ordering", "sort", "sum"]
        cases.append("renamed" if renamed and i == 0 else "labels")
        cases.extend(f"subtotal({value})" for value in (1, 2, 3, 5, 8, 13))
        for case in cases:
            kind = {"sort": "bench", "sum": "jitter"}.get(case, "test")
            lifetime = "suite" if case == "catalog" else "none"
            expected[f"{suite}/{case}"] = (kind, case == "lookup", lifetime, False)

    actual = {row["name"]: (row["kind"], row["async"], row["fixtureLifetime"], row["skipped"]) for row in inventory}
    if len(inventory) != len(expected) or actual != expected:
        raise RuntimeError(f"Incorrect inventory ({len(inventory)} cases): {actual.items() ^ expected.items()}")


def verify_run(exe: Path, groups: int, renamed: bool) -> None:
    inventory = json.loads(run([str(exe), "--list-json"]))
    verify_inventory(inventory, groups, renamed)
    output = run([str(exe), "--no-color", "--kind=all", "--bench-epochs=1", "--bench-warmup=0",
                  "--bench-min-epoch-time-s=0.00001", "--bench-min-total-time-s=0"])
    if f"Summary: passed {len(inventory)}/{len(inventory)};" not in output:
        raise RuntimeError(f"Incomplete suite execution: {output[-500:]}")


def account(actions: list[dict], layout: str, step: str, groups: int, private_module: bool = False) -> dict:
    outputs = [name for edge in actions for name in edge["outputs"]]
    objects = [Path(name).name for name in outputs if name.endswith(".o")]
    bodies = [name for name in objects if name.startswith("orders") and name.endswith(".cpp.o")]
    registrations = [name for name in objects if name.endswith(".gentest.cpp.o")]
    interfaces = [name for name in objects if name.endswith(".cppm.o")]
    bmis = [name for name in outputs if name.endswith(".bmi")]
    # CMake synthesizes a separate Ninja target for the standard library.
    std = [name for name in bmis if "@cmake_cxx_std" in name]

    def seconds(suffix: str) -> float:
        return sum(edge["end_ms"] - edge["start_ms"] for edge in actions
                   if any(name.endswith(suffix) for name in edge["outputs"])) / 1000

    generated = any(name.endswith((".gentest.cpp", ".mock_manifest.json")) for name in outputs)
    if step == "unchanged" and actions:
        raise RuntimeError(f"Unexpected work: {outputs}")
    if step != "unchanged" and "suite" not in outputs:
        raise RuntimeError(f"{step}: missing link")

    # The private module belongs to the executable and survives declaration edits.
    expected_module = int(private_module and step == "clean")
    if interfaces.count("registration.cppm.o") != expected_module or sum(
        n.endswith("/gentest_registration.pcm") for n in outputs
    ) != expected_module:
        raise RuntimeError(f"{step}: unexpected registration module build: {outputs}")

    if step == "clean":
        expected_interfaces = 0 if layout == "headers" else groups + expected_module
        if len(interfaces) != expected_interfaces or len(registrations) != groups:
            raise RuntimeError(f"Unexpected compilation: {objects}")
        if len(std) != int(layout == "modules-std") or (layout == "headers" and bmis):
            raise RuntimeError(f"Unexpected module dependencies: {bmis}")
    if step in ("clean", "all-bodies"):
        if sorted(bodies) != sorted(f"orders{i:03}.cpp.o" for i in range(groups)):
            raise RuntimeError(f"Missing test bodies: {bodies}")
    if step in ("body", "all-bodies"):
        rebuilt_module = bmis or any(name.endswith(".pcm") for name in outputs)
        wrong_body = step == "body" and bodies != ["orders000.cpp.o"]
        if generated or rebuilt_module or objects != bodies or wrong_body:
            raise RuntimeError(f"Unexpected work on body edit: {outputs}")
    if step in ("clean", "declaration") and (not generated or not registrations):
        raise RuntimeError(f"{step}: missing registration")
    return dict(bodies=len(bodies), interfaces=len(interfaces), registrations=len(registrations),
                imported_bmis=len(bmis), codegen_s=seconds(".gentest.cpp"), object_s=seconds(".o"),
                bmi_s=seconds(".bmi"), link_s=seconds("suite"))


def verify_reuse(log: str, step: str, groups: int) -> int:
    hits = sorted(Path(source).name for source in re.findall(r"discovery hit for '([^']+)'", log))
    expected = sorted(f"orders{i:03}.cppm" for i in range(1, groups)) if step == "declaration" else []
    if hits != expected or log.count("reused precompiled module 'gentest'") != int(step == "declaration"):
        raise RuntimeError(f"{step}: expected discovery hits for {expected} and module reuse on the declaration edit, got:\n{log}")
    return len(hits)


def sample(root: Path, layout: str, args: argparse.Namespace, settings: dict) -> dict:
    src, build = root / "src", root / "out"
    generate(src, layout, args.groups)
    command = ["cmake", "-G", "Ninja", "-S", str(src), "-B", str(build), "-DCMAKE_BUILD_TYPE=Release",
               "-DCMAKE_CXX_COMPILER_LAUNCHER=", f"-DCMAKE_PREFIX_PATH={args.gentest_prefix}",
               f"-DGENTEST_CODEGEN_JOBS={args.jobs}", f"-DLAYOUT={layout}"]
    reuse = args.reuse_modules and layout != "headers"
    if reuse:
        command.append("-DGENTEST_CODEGEN_REUSE_MODULES=ON")
    if args.codegen:
        command.append(f"-DGENTEST_CODEGEN_EXECUTABLE={args.codegen}")
    run(command)

    # Record the effective compiler and flags before the temporary build is removed.
    private_module = plans_registration_module(build)
    cache = {"private_registration_module": private_module}
    for line in (build / "CMakeCache.txt").read_text().splitlines():
        if line.startswith(("CMAKE_CXX_COMPILER:", "CMAKE_CXX_FLAGS:", "CMAKE_CXX_FLAGS_RELEASE:",
                            "GENTEST_CODEGEN_", "gentest_DIR:", "fmt_DIR:")) and "=" in line:
            key, value = line.split("=", 1)
            cache[key.split(":")[0]] = value
    cache["compiler"] = run([cache["CMAKE_CXX_COMPILER"], "--version"]).splitlines()[0]
    if settings.setdefault(layout, cache) != cache:
        raise RuntimeError(f"Build settings changed between samples for {layout}")

    env = dict(os.environ, GENTEST_CODEGEN_LOG_CACHE="1", GENTEST_CODEGEN_LOG_PRECOMPILE="1") if reuse else None
    results = {}
    for step in ("clean", "unchanged", "body", "all-bodies", "declaration"):
        if step == "body":
            replace_once(src / "orders000.cpp", "quantity * 17", "17 * quantity")
        elif step == "all-bodies":
            for body in src.glob("*.cpp"):
                replace_once(body, 'key == "widget"', 'key.compare("widget") == 0')
        elif step == "declaration":
            suffix = ".hpp" if layout == "headers" else ".cppm"
            replace_once(src / ("orders000" + suffix), 'test("labels")', 'test("renamed")')

        # Time Ninja alone, including dependency scanning and linking.
        before = read_ninja_log(build)
        start = time.perf_counter()
        log = run(["ninja", "-C", str(build), f"-j{args.jobs}", "suite"], env=env)
        wall = time.perf_counter() - start

        actions = ninja_actions(new_ninja_lines(before, read_ninja_log(build)))
        stats = account(actions, layout, step, args.groups, private_module)
        if reuse:
            stats["discovery_hits"] = verify_reuse(log, step, args.groups)
        if layout != "headers":
            verify_registration_imports(build, args.groups, private_module)
        verify_run(build / "suite", args.groups, step == "declaration")
        results[step] = dict(wall_s=wall, **stats)
        print(f"{layout:13} {step:12} {wall:8.3f}s  codegen {stats['codegen_s']:7.3f}s", flush=True)
    return results


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gentest-prefix", type=Path, required=True)
    parser.add_argument("--codegen", type=Path)
    parser.add_argument("--reuse-modules", action="store_true", help="Require module and discovery reuse on Linux")
    parser.add_argument("--groups", type=int, default=24)
    parser.add_argument("--jobs", type=int, default=8)
    parser.add_argument("--samples", type=int, default=3)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if min(args.groups, args.jobs, args.samples) < 1:
        parser.error("groups, jobs and samples must be positive")
    args.gentest_prefix = args.gentest_prefix.resolve(strict=True)
    if args.codegen:
        args.codegen = args.codegen.resolve(strict=True)
    args.output.parent.mkdir(parents=True, exist_ok=True)

    os.environ["CCACHE_DISABLE"] = "1"
    samples = []
    report = dict(groups=args.groups, jobs=args.jobs, samples=samples, settings={}, platform=platform.platform(),
                  cmake=run(["cmake", "--version"]).splitlines()[0], ninja=run(["ninja", "--version"]).strip())
    for i in range(args.samples):
        # Rotate which layout gets the first build of each sample.
        offset = i % len(LAYOUTS)
        samples.append({})
        for layout in LAYOUTS[offset:] + LAYOUTS[:offset]:
            with tempfile.TemporaryDirectory() as work:
                samples[-1][layout] = sample(Path(work), layout, args, report["settings"])
            args.output.write_text(json.dumps(report, indent=2) + "\n")

    print("median wall seconds", *LAYOUTS)
    for step in samples[0]["headers"]:
        print(step, *(f"{statistics.median(s[layout][step]['wall_s'] for s in samples):.3f}" for layout in LAYOUTS))


if __name__ == "__main__":
    main()
