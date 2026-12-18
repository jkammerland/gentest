#!/usr/bin/env python3
"""Measure a named-module consumer against an installed gentest with Ninja."""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import shutil
import statistics
import subprocess
import tempfile
import time

from bench_developer_cycle import new_ninja_lines, ninja_actions, read_ninja_log, replace_once

ROOT = Path(__file__).resolve().parents[1]
TARGET = "module_registration_cross_primary_tests"
EXPECTED = ["story116/consumer/cross_primary/01_set", "story116/consumer/cross_primary/02_observe"]


def run(command: list[str], *, env: dict[str, str] | None = None) -> str:
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env)
    if result.returncode:
        raise RuntimeError(f"{command} exited {result.returncode}:\n{result.stdout}")
    return result.stdout


REGISTRATION_PROVIDER = "gentest__registration@synth_"


def registration_plan(build: Path, settings: dict) -> str:
    # Each benchmark tree has one layout and the same interface count per executable.
    plan = (build / "build.ninja").read_text()
    private = "registration.cppm.o" in plan
    installed = REGISTRATION_PROVIDER in plan
    if private and installed:
        raise RuntimeError(f"Mixed registration providers in {build}")

    mode = "installed" if installed else "private" if private else "headers"
    if settings.setdefault("registration_module", mode) != mode:
        raise RuntimeError("Registration strategy changed across builds")
    settings["private_registration_module"] = private
    return mode


def verify_registration_outputs(outputs: list[str], mode: str) -> None:
    # One executable either builds its own interface or consumes the installed BMI.
    names = [Path(name).name for name in outputs]
    bmis = sum(REGISTRATION_PROVIDER in name and name.endswith(".bmi") for name in outputs)
    if (names.count("registration.cppm.o") != int(mode == "private")
            or names.count("gentest_registration.pcm") != int(mode == "private")
            or bmis != int(mode == "installed")):
        raise RuntimeError(f"Unexpected registration module build for {mode}: {outputs}")


def verify_registration_imports(build: Path, count: int, mode: str) -> None:
    # Ninja can compile the module even if no wrapper imports it.
    sources = list(build.glob("gentest/*/tu_*.registration.gentest.cpp"))
    if len(sources) != count:
        raise RuntimeError(f"Expected {count} registration sources under {build}, got {len(sources)}")
    for source in sources:
        if ("import gentest_registration;" in source.read_text().splitlines()) != (mode != "headers"):
            raise RuntimeError(f"Unexpected registration imports in {source}")


def phase_seconds(step: str, actions: list[dict]) -> tuple[float, float, float]:
    if step == "unchanged" and actions:
        raise RuntimeError(f"Unexpected work in unchanged build: {actions}")

    outputs = [name for edge in actions for name in edge["outputs"]]
    if step == "clean":
        if not any(name.endswith(".mock_manifest.json") for name in outputs):
            raise RuntimeError("Missing mock inspection in clean build")
        # Ninja records both relative and absolute aliases for generated files.
        registrations = {Path(name).name for name in outputs if name.endswith(".registration.gentest.cpp")}
        if len(registrations) != 2:
            raise RuntimeError(f"Expected two module registrations, got {registrations}")
    for unit in ("consumer", "provider"):
        if step in ("clean", unit) and not any(name.endswith(f"/{unit}.cppm.o") for name in outputs):
            raise RuntimeError(f"{step} build missed {unit}.cppm")

    if step == "implementation":
        compiled = [Path(name).name for name in outputs if name.endswith((".o", ".pcm", ".bmi", ".gcm"))]
        if compiled != ["cases_impl.cpp.o"] or TARGET not in outputs:
            raise RuntimeError(f"Expected only implementation compilation and relink, got {outputs}")

    # Count a multi-output edge once even if it generated two registrations.
    def seconds(*suffixes: str, exclude: str | None = None) -> float:
        return sum(
            edge["end_ms"] - edge["start_ms"] for edge in actions
            if any(name.endswith(suffixes) for name in edge["outputs"])
            and not (exclude and any(name.endswith(exclude) for name in edge["outputs"]))
        ) / 1000

    # Charge a combined scan to registration only.
    registration = ".registration.gentest.cpp"
    return seconds(".mock_manifest.json", exclude=registration), seconds(registration), seconds(".bmi", ".o")


def verify_module_build(step: str, log: str, reuse_modules: bool, actions: list[dict]) -> None:
    # Older packages inspect mocks in a separate Ninja command.
    scans = sum(
        any(name.endswith((".mock_manifest.json", ".registration.gentest.cpp")) for name in edge["outputs"])
        for edge in actions
    )
    if step == "implementation":
        if scans or "module precompile command for" in log or "reused precompiled module" in log:
            raise RuntimeError("Unexpected module scan on implementation edit")
        return

    if scans not in (1, 2) or (reuse_modules and scans != 1):
        raise RuntimeError(f"{step}: unexpected number of module scans: {scans}")

    expected_hit = reuse_modules and step in ("consumer", "provider")
    hits = log.count("reused precompiled module 'gentest'")
    builds = log.count("module precompile command for 'gentest':")
    if hits != int(expected_hit) or builds != scans - int(expected_hit):
        raise RuntimeError(f"{step}: expected reuse={expected_hit}, got {hits} hits and {builds} precompiles")


def sample(root: Path, prefix: Path, *, reuse_modules: bool = False) -> dict[str, tuple[float, ...]]:
    src = root / "src"
    build = root / "build"
    shutil.copytree(ROOT / "tests/cmake/module_registration_cross_primary", src)
    run([
        "cmake", "-G", "Ninja", "-S", str(src), "-B", str(build), "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_CXX_COMPILER_LAUNCHER=", "-DGENTEST_CODEGEN_JOBS=1", f"-DGENTEST_SOURCE_DIR={ROOT}",
        f"-DGENTEST_FIXTURE_PREFIX={prefix}",
        # Compare cold and cached private precompiles on the same build graph.
        "-DGENTEST_CODEGEN_SHARE_MODULES=OFF",
        f"-DGENTEST_CODEGEN_REUSE_MODULES={'ON' if reuse_modules else 'OFF'}",
    ])

    build_env = dict(os.environ, GENTEST_CODEGEN_LOG_PRECOMPILE="1")
    results = {}
    for step in ("clean", "unchanged", "implementation", "consumer", "provider"):
        if step == "implementation":
            replace_once(src / "cases_impl.cpp", "fixture.value, 41", "fixture.value, 40 + 1")
        elif step == "consumer":
            replace_once(src / "consumer.cppm", "fixture.value = 41;", "fixture.value = 40 + 1;")
        elif step == "provider":
            replace_once(src / "provider.cppm", "++setup_count;", "setup_count += 1;")

        before = read_ninja_log(build)
        start = time.perf_counter()
        log = run(["ninja", "-C", str(build), "-j2", TARGET], env=build_env)
        wall = time.perf_counter() - start
        if os.environ.get("GENTEST_CODEGEN_LOG_PRECOMPILE"):
            print(f"{step}:\n{log}", end="")

        actions = ninja_actions(new_ninja_lines(before, read_ninja_log(build)))
        results[step] = wall, *phase_seconds(step, actions)

        if step != "unchanged":
            verify_module_build(step, log, reuse_modules, actions)

        # Keep test enumeration and execution outside the timer.
        exe = str(build / TARGET)
        inventory = run([exe, "--list-tests", "--no-color"]).splitlines()
        if sorted(inventory) != EXPECTED:
            raise RuntimeError(f"Unexpected test list: {inventory}")
        run([exe, "--no-color"])

    return results


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gentest-prefix", type=Path, required=True)
    parser.add_argument("--samples", type=int, default=3)
    parser.add_argument("--reuse-modules", action="store_true", help="Enable reuse of the precompiled gentest module")
    args = parser.parse_args()
    if args.samples < 1:
        parser.error("--samples must be positive")

    os.environ["CCACHE_DISABLE"] = "1"
    print("sample   scenario          wall   inspect  register   compile  (seconds)")
    samples = []
    for _ in range(args.samples):
        with tempfile.TemporaryDirectory() as work:
            samples.append(sample(Path(work), args.gentest_prefix.resolve(strict=True), reuse_modules=args.reuse_modules))
        for step, values in samples[-1].items():
            print(f"{len(samples):6}   {step:12}", *(f"{value:9.3f}" for value in values), flush=True)

    for step in samples[0]:
        medians = [statistics.median(column) for column in zip(*(s[step] for s in samples))]
        print(f"median   {step:12}", *(f"{value:9.3f}" for value in medians))


if __name__ == "__main__":
    main()
