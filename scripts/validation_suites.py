#!/usr/bin/env python3
"""Shared commands for the recording and alternate-build-system acceptance lanes.

Dependency installation belongs to the caller. This module neither provisions
machines nor publishes evidence; CI and validate_local use the same commands.
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass, field
import os
from pathlib import Path
import shutil
import subprocess
import sys

from llvm_tools import HOST_TOOLS, LLVM_MAJOR, select_toolchain


@dataclass
class Command:
    args: list[str]
    cwd: Path
    env: dict[str, str] = field(default_factory=dict)


def suite_commands(suite: str, source: Path, work: Path, *, jobs: int = 2,
                   codegen: Path | None = None, serializers: str = "",
                   cc: str = f"clang-{LLVM_MAJOR}", cxx: str = f"clang++-{LLVM_MAJOR}",
                   host_clang: str = "", host_scan_deps: str = "") -> list[Command]:
    source, work = source.resolve(), work.resolve()
    common = {"CC": cc, "CXX": cxx, "CCACHE_DISABLE": "1"}
    host_clang = host_clang or cxx
    if codegen:
        common.update(GENTEST_CODEGEN=str(codegen), GENTEST_CODEGEN_HOST_CLANG=host_clang)
    commands: list[Command] = []
    example = work / "example"

    def add(*args: object, env: dict[str, str] | None = None, cwd: Path = source):
        commands.append(Command([str(a) for a in args], cwd, common | (env or {})))

    def downstream(script: str, *options: str):
        args = ["cmake", f"-DSOURCE_DIR={source}", f"-DBUILD_ROOT={work / 'downstream'}"]
        if codegen:
            args.append(f"-DPROG={codegen}")
        add(*args, *options, "-P", source / "tests/cmake/scripts" / script)

    def consumer(prefix: list[str]):
        add(*prefix, "--list")
        for case, kind in [("module_test", "test"), ("module_mock", "test"),
                           ("log_sink", "test"), ("module_bench", "bench"), ("module_jitter", "jitter")]:
            add(*prefix, f"--run=consumer/consumer/{case}", f"--kind={kind}")

    def copy_example(build_file: str):
        # Name the sources, because a developer's folder can also hold a build or a link to this checkout.
        origin = source / "examples" / suite
        add("cmake", "-E", "copy_directory", origin / "tests", example / "tests")
        add("cmake", "-E", "copy", origin / build_file, origin / "payment.hpp", example)

    if suite == "recording":
        if not serializers:
            raise ValueError("recording needs --serializers (installed Glaze and cbor_tags prefix)")
        build, install = work / "build", work / "install"
        add("cmake", "--preset=debug-system", "-B", build,
            f"-DCMAKE_C_COMPILER={cc}", f"-DCMAKE_CXX_COMPILER={cxx}",
            f"-DCMAKE_PREFIX_PATH={serializers}", "-DGENTEST_ENABLE_RECORDING_ADAPTER_TESTS=ON",
            "-DGENTEST_ENABLE_PACKAGE_TESTS=OFF",
            "-Dgentest_INSTALL=ON", f"-DCMAKE_INSTALL_PREFIX={install}")
        add("cmake", "--build", build, "--parallel", jobs, "--target",
            "gentest_recording_tests", "gentest_recording_lifetime_tests", "gentest_recording_shared_payloads_tests",
            "gentest_record_json_tests", "gentest_record_cbor_tests", "gentest_record_json_noexceptions", "gentest_main")
        add("ctest", "--test-dir", build, "--output-on-failure", "--no-tests=error",
            "--output-junit", work / "recording.xml", "-R", "^runtime_record")
        # Installation exports libraries beyond the selected recording targets.
        # Let the native install target build its complete dependency closure.
        add("cmake", "--build", build, "--parallel", jobs, "--target", "install")
        add("cmake", "-S", source / "examples/08_recording", "-B", example, "-G", "Ninja",
            f"-DCMAKE_CXX_COMPILER={cxx}", f"-DCMAKE_PREFIX_PATH={install};{serializers}",
            "-DRECORDING_WITH_GLAZE=ON", "-DRECORDING_WITH_CBOR=ON")
        add("cmake", "--build", example, "--parallel", jobs)
        add("ctest", "--test-dir", example, "--output-on-failure", "--no-tests=error",
            "--output-junit", work / "example.xml")
        add(sys.executable, source / "tests/scripts/check_example_reports.py",
            example / ("recording_tests.exe" if os.name == "nt" else "recording_tests"),
            "recording", example / "reports", "--expect-json", "--expect-cbor")
    elif suite == "bazel":
        common["GENTEST_BAZEL_LOCAL_CLANG"] = host_clang
        if host_scan_deps:
            common["GENTEST_BAZEL_LOCAL_CLANG_SCAN_DEPS"] = host_scan_deps
        bazel = ["bazel", f"--output_user_root={work / 'cache'}"]
        # CI puts work under the checkout; Bazel 9 rejects its default repo contents cache there.
        flags = ["--experimental_cpp_modules", "--repo_contents_cache=", f"--symlink_prefix={work / 'bazel-'}", f"--jobs={jobs}",
                 "--action_env=CCACHE_DISABLE=1", "--host_action_env=CCACHE_DISABLE=1",
                 "--action_env=CC", "--action_env=CXX", "--host_action_env=CC", "--host_action_env=CXX",
                 "--repo_env=CC", "--repo_env=CXX", "--repo_env=GENTEST_BAZEL_LOCAL_CLANG"]
        if host_scan_deps:
            flags.append("--repo_env=GENTEST_BAZEL_LOCAL_CLANG_SCAN_DEPS")
        add(*bazel, "test", *flags, "--test_output=errors", "//:gentest_unit_bazel", "//:gentest_integration_bazel",
            "//:gentest_fixtures_bazel", "//:gentest_skiponly_bazel", "//:gentest_death", "//:codegen_check_invalid",
            "//:gentest_process_smoke", "//:gentest_udp_relay_smoke", "//:gentest_team_smoke", "//:gentest_notifications_native_smoke")
        for style in ["header", "module"]:
            name = f"gentest_consumer_{style}_bazel"
            add(*bazel, "build", *flags, f"//:{name}")
            consumer([str(work / "bazel-bin" / name)])
        add(*bazel, "test", *flags, f"--symlink_prefix={work / 'example-'}", "//...", cwd=source / "examples/bazel")
        downstream("CheckBazelBzlmodConsumer.cmake")
    elif suite == "meson":
        if not codegen:
            raise ValueError("meson needs --codegen")
        add("meson", "setup", work / "build", f"-Dcodegen_path={codegen}", f"-Dcodegen_host_clang={host_clang}")
        add("meson", "compile", "-C", work / "build", "-j", jobs)
        add("meson", "test", "-C", work / "build", "--print-errorlogs")
        # The example takes this checkout as its subproject instead of downloading gentest.
        copy_example("meson.build")
        add("cmake", "-E", "make_directory", example / "subprojects")
        add("cmake", "-E", "create_symlink", source, example / "subprojects/gentest")
        add("meson", "setup", example / "build", example,
            f"-Dgentest:codegen_path={codegen}", f"-Dgentest:codegen_host_clang={host_clang}")
        add("meson", "compile", "-C", example / "build", "-j", jobs)
        add("meson", "test", "-C", example / "build", "--print-errorlogs")
        downstream("CheckMesonWrapConsumer.cmake")
    elif suite == "xmake":
        if not codegen:
            raise ValueError("xmake needs --codegen")
        add("xmake", "f", "-c", "-y", "-m", "release", "-o", work / "build", f"--cc={cc}", f"--cxx={cxx}")
        add("xmake", "build", "-y", "-j", jobs)
        for name in ["unit", "integration", "fixtures", "skiponly"]:
            add("xmake", "r", "-y", f"gentest_{name}_xmake", "--fail-on-empty")
        add("xmake", "test", "-y", "gentest_death/death")
        add("xmake", "r", "-y", "gentest_process_smoke")
        add("xmake", "r", "-y", "gentest_udp_relay_smoke")
        add("xmake", "r", "-y", "gentest_team_smoke")
        add("xmake", "r", "-y", "gentest_notifications_native_smoke")
        for style in ["header", "module"]:
            consumer(["xmake", "r", "-y", f"gentest_consumer_{style}_xmake"])
        downstream("CheckXmakeHeaderConsumer.cmake", "-DREQUIRE_XMAKE=ON", f"-DC_COMPILER={cc}",
                   f"-DGENTEST_CODEGEN_HOST_CLANG={host_clang}", f"-DPython3_EXECUTABLE={sys.executable}")
        downstream("CheckXmakeXrepoConsumer.cmake", f"-DC_COMPILER={cc}", f"-DCXX_COMPILER={cxx}")

        # That check leaves a gentest installation, built with the same compiler, for the example.
        prefix = {"GENTEST_PREFIX": str(work / "downstream/xrepo_pkg/i")}
        copy_example("xmake.lua")
        add("xmake", "f", "-P", ".", "-c", "-y", "-m", "debug", f"--cc={cc}", f"--cxx={cxx}", env=prefix, cwd=example)
        add("xmake", "build", "-P", ".", "-y", "-j", jobs, env=prefix, cwd=example)
        add("xmake", "test", "-P", ".", "-y", env=prefix, cwd=example)
    else:
        raise ValueError(f"Unknown acceptance suite: {suite}")
    return commands


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("suite", choices=["recording", "bazel", "meson", "xmake"])
    parser.add_argument("--source", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--work", type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--codegen", type=Path)
    parser.add_argument("--serializers", default=os.environ.get("GENTEST_SERIALIZER_PREFIX", ""))
    parser.add_argument("--cc", default=os.environ.get("CC", ""))
    parser.add_argument("--cxx", default=os.environ.get("CXX", ""))
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    # CC/CXX belong to the target lane; host LLVM selection is independent.
    toolchain = select_toolchain(required=HOST_TOOLS)
    args.cc = args.cc or toolchain.tools["clang"]
    args.cxx = args.cxx or toolchain.tools["clang++"]
    args.work.mkdir(parents=True, exist_ok=True)
    commands = suite_commands(args.suite, args.source, args.work, jobs=args.jobs, codegen=args.codegen,
                              serializers=args.serializers, cc=args.cc, cxx=args.cxx, host_clang=toolchain.host_clang,
                              host_scan_deps=toolchain.tools["clang-scan-deps"])
    for command in commands:
        print("+", subprocess.list2cmdline(command.args), flush=True)
        subprocess.run(command.args, cwd=command.cwd, env=os.environ | command.env | toolchain.environment(), check=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
