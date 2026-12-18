"""Rebuild one consumer as files enter and leave its test suite."""

import argparse
import json
from pathlib import Path
import subprocess


def run(*command):
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if result.returncode:
        raise RuntimeError(f"{command} failed ({result.returncode})\n{result.stdout}")
    return result.stdout


def check(label, actual, expected):
    if actual != expected:
        raise AssertionError(f"{label}: expected {expected}, got {actual}")


def update_sources(mode, previous, names):
    for name in set(previous) - set(names):
        suffixes = {"modules": ["cppm"], "sources": ["cpp", "hpp"]}.get(mode, ["hpp"])
        for suffix in suffixes:
            Path(f"case_{name}.{suffix}").unlink()

    # Leave unchanged files untouched so a stale build graph is observable.
    for name in set(names) - set(previous):
        case = f"[[gentest::test]] inline void member_{name}() {{}}\n"
        if mode == "modules":
            Path(f"case_{name}.cppm").write_text(f"export module unit_{name};\nimport gentest;\nexport {case}")
        else:
            Path(f"case_{name}.hpp").write_text("#pragma once\n" + case)
            if mode == "sources":
                Path(f"case_{name}.cpp").write_text(f'#include "case_{name}.hpp"\n')

    suffix = {"sources": "cpp", "modules": "cppm"}.get(mode, "hpp")
    return [f"case_{name}.{suffix}" for name in names]


def build_cmake(args, files, first):
    sources = " ".join(files)
    modules = args.mode == "modules"
    declaration = "FILE_SET cases TYPE CXX_MODULES FILES " if modules else ""
    registration = "MODULE_REGISTRATION FILE_SET cases" if modules else f"SOURCES {sources}"
    Path("CMakeLists.txt").write_text(f"""cmake_minimum_required(VERSION 4.5)
project(probe LANGUAGES CXX)
enable_testing()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_EXTENSIONS OFF)
find_package(gentest CONFIG REQUIRED)
add_executable(probe)
target_sources(probe PRIVATE {declaration}{sources})
target_link_libraries(probe PRIVATE gentest::gentest_main {"gentest::gentest" if modules else ""})
gentest_attach_codegen(probe {registration})
gentest_discover_tests(probe FAIL_ON_EMPTY)
""")
    if first:
        run(args.cmake, "-S", ".", "-B", "out", "-G", "Ninja", *args.configure)
    run(args.cmake, "--build", "out", "--target", "probe", "--parallel", "2")


def build_xmake(args, project, files):
    headers = ", ".join(json.dumps(file) for file in files)
    Path("xmake.lua").write_text(project + f"""
target("probe")
    set_kind("binary")
    gentest_attach_codegen({{
        name = "probe",
        headerfiles = {{{headers}}},
        output_dir = path.join(current_gen_root(), "probe"),
        deps = {{"gentest_main"}},
    }})
""")
    build = [args.xmake, "build", "-P", ".", "-F", "xmake.lua", "-y", "-j2", "-v", "probe"]
    changed = run(*build)
    if "--tu-out-dir" not in changed:
        raise AssertionError(f"Changed inputs did not trigger discovery:\n{changed}")
    unchanged = run(*build)
    if "--tu-out-dir" in unchanged:
        raise AssertionError(f"Unchanged build reran discovery:\n{unchanged}")


def check_outputs(args, names, files):
    expected = [f"member_{name}" for name in names]
    if args.mode != "xmake":
        tests = json.loads(run(args.ctest, "--test-dir", "out", "--show-only=json-v1"))["tests"]
        check("CTest discovery", sorted(test["name"] for test in tests), expected)
        run(args.ctest, "--test-dir", "out", "--no-tests=error", "--output-on-failure")

    listing = run(args.binary, "--list")
    check("test list", sorted(line.split()[0] for line in listing.splitlines() if line.strip()), expected)
    output = run(args.binary, "--no-color")
    if f"Summary: passed {len(names)}/{len(names)};" not in output:
        raise AssertionError(output)

    manifest_path, = args.generated.glob("*/probe*.artifact_manifest.json")
    manifest = json.loads(manifest_path.read_text())
    check("scan inputs", [Path(item["source"]).name for item in manifest["sources"]], files)
    stems = [f"tu_{index:04d}_case_{name}" for index, name in enumerate(names)]
    suffix = "registration" if args.mode == "modules" else "header_registration"
    registrations = [f"{stem}.{suffix}.gentest.cpp" for stem in stems]
    check("manifest", [Path(item["path"]).name for item in manifest["artifacts"]], registrations)
    headers = [f"{stem}.gentest.h" for stem in stems] if args.mode == "modules" else []
    actual = sorted(path.name for path in manifest_path.parent.glob("tu_*.gentest.*"))
    check("generated files", actual, sorted(registrations + headers))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["headers", "sources", "modules", "xmake"])
    parser.add_argument("--cmake")
    parser.add_argument("--ctest")
    parser.add_argument("--xmake")
    parser.add_argument("--binary", type=Path, default=Path("out/probe"))
    parser.add_argument("--generated", type=Path, default=Path("out/gentest"))
    parser.add_argument("configure", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    # Only the test wrappers create this single-use marker in a disposable copy.
    Path(".gentest-lifecycle-workspace").unlink()
    project = Path("xmake.lua").read_text() if args.mode == "xmake" else None
    previous = ""
    for names in ("bd", "abd", "ad", "ac", "a", "ab", "bd"):
        print(f"{args.mode}: {previous or 'empty'} -> {names}", flush=True)
        files = update_sources(args.mode, previous, names)
        if project is None:
            build_cmake(args, files, not previous)
        else:
            build_xmake(args, project, files)
        check_outputs(args, names, files)
        previous = names


if __name__ == "__main__":
    main()
