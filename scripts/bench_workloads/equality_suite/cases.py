"""Generate one integer equality assertion per test for each framework."""

from __future__ import annotations

from pathlib import Path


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
