#!/usr/bin/env python3
"""
Benchmark compile times for gentest components.

- Measures time to build the generator tool (gentest_codegen) separately.
- Measures time to build each test target (e.g., gentest_unit_tests) with optional clean.

Usage examples:
  python3 scripts/bench_compile.py --build-dir build/debug-system
  python3 scripts/bench_compile.py --build-dir build/debug --jobs 4 --no-clean
  python3 scripts/bench_compile.py --preset release                 # use a CMake preset

Options:
  --build-dir   Path to an existing Ninja or Ninja Multi-Config build tree
  --config      Multi-config setting (e.g., Debug, Release) with Ninja Multi-Config
  --jobs        Parallel jobs to pass to cmake --build (default: 1 for stability)
  --codegen-jobs  Require the configured GENTEST_CODEGEN_JOBS value (0=auto)
  --no-clean    Do not pass --clean-first for each timed build
  --codegen-only  Build generation targets and their prerequisites only
  --targets     Explicit targets to time (comma-separated). If omitted, targets
                are discovered from `cmake --build --target help` and filtered
                to names ending in `_tests`, plus `gentest_concurrency_tests`.

Writes results to <build-dir>/compile_bench.json and prints a summary.
"""
import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path


def run(cmd, **kwargs):
    return subprocess.run(cmd, check=True, **kwargs)


def cmake_build(build_dir, target=None, jobs=1, clean_first=True, config=None, preset=None):
    if preset:
        cmd = ["cmake", "--build", "--preset", preset]
    else:
        cmd = ["cmake", "--build", str(build_dir)]
    if target:
        cmd += ["--target", target]
    if config:
        cmd += ["--config", config]
    if clean_first:
        cmd += ["--clean-first"]
    if jobs:
        cmd += ["-j", str(jobs)]
    start = time.perf_counter()
    proc = run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    end = time.perf_counter()
    return end - start, proc


def generation_targets(build_dir, config=None, preset=None) -> dict[str, str]:
    # The generation target owns prerequisite mocks, the compilation database
    # and Ninja's dependency records for the following compile.
    _, result = cmake_build(build_dir, target="help", clean_first=False, config=config, preset=preset)
    names = {line.partition(":")[0] for line in result.stdout.decode(errors="replace").splitlines()}
    # Match the original name by its CMake target ID. Punctuation such as
    # '-' becomes '_' in the identifier, so the hash disambiguates siblings.
    targets = {}
    for name in names:
        identifier = re.sub(r"[^a-zA-Z0-9_]", "_", name)
        if identifier[:1].isdigit():
            identifier = "_" + identifier
        suffix = hashlib.sha256(name.encode()).hexdigest()[:12]
        generation = f"gentest_codegen_{identifier}_{suffix}"
        if generation in names:
            targets[name] = generation
    return targets


def check_codegen_jobs(build_dir: Path, jobs: int) -> None:
    cache = (build_dir / "CMakeCache.txt").read_text(encoding="utf-8")
    match = re.search(r"^GENTEST_CODEGEN_JOBS:\w+=(\d+|(?i:auto))$", cache, re.MULTILINE)
    configured = None
    if match:
        configured = 0 if match[1].upper() == "AUTO" else int(match[1])
    if jobs < 0 or configured != jobs:
        raise ValueError(f"configure {build_dir} with -DGENTEST_CODEGEN_JOBS={jobs} before benchmarking")
    if jobs != 1 and os.getenv("GENTEST_CODEGEN_FORCE_SERIAL_PARSE", "0") != "0":
        raise ValueError("forced serial parsing conflicts with the requested codegen job count")


def main():
    ap = argparse.ArgumentParser()
    selector = ap.add_mutually_exclusive_group(required=True)
    selector.add_argument("--build-dir", default=None)
    selector.add_argument("--preset", default=None, help="CMake preset name to build/time")
    ap.add_argument("--config", default=None)
    ap.add_argument("--jobs", type=int, default=1)
    ap.add_argument("--codegen-jobs", type=int, default=None, help="Require this GENTEST_CODEGEN_JOBS configuration")
    ap.add_argument("--no-clean", action="store_true")
    ap.add_argument("--codegen-only", action="store_true")
    ap.add_argument("--targets", default=None, help="Comma-separated target names to build and time")
    args = ap.parse_args()
    if not (args.preset or args.build_dir):
        ap.error("provide a nonempty --build-dir or --preset")

    if not args.preset:
        build_dir = Path(args.build_dir)
        if not build_dir.exists():
            print(f"error: build dir not found: {build_dir}", file=sys.stderr)
            return 2
    else:
        build_dir = None

    # Check before --clean-first can invalidate an existing build.
    if args.codegen_jobs is not None:
        try:
            check_codegen_jobs(build_dir or Path("build") / args.preset, args.codegen_jobs)
        except (OSError, ValueError) as exc:
            ap.error(str(exc))

    generation = generation_targets(build_dir, args.config, args.preset)
    if args.targets is not None:
        targets = [name.strip() for name in args.targets.split(",") if name.strip()]
    else:
        targets = sorted(name for name in generation if name.startswith("gentest_") and name.endswith("_tests"))
    if not targets:
        ap.error("no generation targets found for the selected build")
    missing = [target for target in targets if target not in generation]
    if missing:
        ap.error("no generation target for " + ", ".join(missing))

    # Time generator tool build separately
    print("[bench] Building generator tool: gentest_codegen ...")
    gen_time, _ = cmake_build(build_dir, target="gentest_codegen", jobs=args.jobs, clean_first=not args.no_clean, config=args.config, preset=args.preset)
    print(f"[bench] gentest_codegen: {gen_time:.3f}s")

    print(f"[bench] Test targets: {', '.join(targets)}")

    results = {
        "build_dir": str(build_dir),
        "config": args.config,
        "jobs": args.jobs,
        "codegen_jobs": args.codegen_jobs,
        "clean_first": not args.no_clean,
        "codegen_only": args.codegen_only,
        "generator": {"target": "gentest_codegen", "elapsed_s": gen_time},
        "generation": {"targets": [], "total_elapsed_s": 0.0},
        "targets": [],
        "total_elapsed_s": 0.0,
    }

    # Time the build target, including prerequisites and any no-op checks.
    gen_total = 0.0
    for t in targets:
        print(f"[bench] Building generation target for {t} ...")
        elapsed, _ = cmake_build(build_dir, target=generation[t], jobs=args.jobs, clean_first=False,
                                 config=args.config, preset=args.preset)
        print(f"[bench] gen[{t}]: {elapsed:.3f}s")
        results["generation"]["targets"].append({"target": t, "build_target": generation[t], "elapsed_s": elapsed})
        gen_total += elapsed
    results["generation"]["total_elapsed_s"] = gen_total

    # Stage 3: compile tests (no clean so we don't re-run generation)
    total = 0.0
    if args.codegen_only:
        print("[bench] Skipping test target builds (--codegen-only).")
    else:
        for t in targets:
            print(f"[bench] Building {t} ...")
            elapsed, _ = cmake_build(build_dir, target=t, jobs=args.jobs, clean_first=False, config=args.config, preset=args.preset)
            print(f"[bench] {t}: {elapsed:.3f}s")
            results["targets"].append({"target": t, "elapsed_s": elapsed})
            total += elapsed

    results["total_elapsed_s"] = total
    out_dir = Path(args.build_dir) if args.build_dir else Path("build")/args.preset
    out_dir.mkdir(parents=True, exist_ok=True)
    out_path = out_dir / "compile_bench.json"
    with out_path.open("w", encoding="utf-8") as f:
        json.dump(results, f, indent=2)
    print(f"[bench] Wrote {out_path}")

    # Human summary
    print("\n=== Compile Benchmark Summary ===")
    print(f"Build dir: {build_dir or '(preset: ' + args.preset + ')'}")
    if args.config:
        print(f"Config:    {args.config}")
    print(f"Jobs:      {args.jobs}")
    print(f"Codegen jobs: {args.codegen_jobs if args.codegen_jobs is not None else '(default)'}")
    print(f"Clean:     {not args.no_clean}")
    print(f"Generator compile:       {gen_time:.3f}s")
    print(f"Generation targets (sum):           {gen_total:.3f}s")
    if args.codegen_only:
        print("Total (targets):         skipped (--codegen-only)")
    else:
        for entry in results["targets"]:
            print(f"{entry['target']:<32} {entry['elapsed_s']:.3f}s")
        print(f"Total (targets):         {total:.3f}s")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
