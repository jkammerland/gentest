#!/usr/bin/env python3
"""Plot rebuild times after adding one case to the two C++23 benchmark suites."""

from __future__ import annotations

import argparse
import csv
from html import escape
import json
import math
from pathlib import Path
from statistics import median

VARIANTS = {
    "gentest": ("gentest", "headers"),
    "gentest-modules": ("gentest", "modules"),
    "doctest": ("doctest", "headers"),
    "catch2": ("Catch2", "headers"),
    "boost_ut": ("Boost.UT", "headers"),
    "boost_ut-modules": ("Boost.UT", "modules"),
    "gtest": ("GoogleTest", "headers"),
}
CASES = {"equality": 5000, "mixed": 288}
BUILDS = 7
COLUMNS = ("suite", "language", "cases", "framework", "mode", "scenario", "builds", "median_s", "min_s", "max_s",
           *(f"build_{i}_s" for i in range(1, BUILDS + 1)))


def summary(times: list[float]) -> tuple[float, float, float]:
    if len(times) != BUILDS or not all(type(t) in (float, int) and math.isfinite(t) and t > 0 for t in times):
        raise ValueError(f"Expected {BUILDS} positive, finite rebuild times")
    return median(times), min(times), max(times)


def write_csv(path: Path, report: dict) -> None:
    # The figure describes the published workload sizes and Ninja settings.
    if (report["count"], report["shards"], report["groups_per_file"], report["jobs"]) != (CASES["equality"], 8, 3, 8):
        raise ValueError("Expected 5,000 equality tests, 8 files, 3 mixed groups per file and 8 jobs")

    rows = []
    for suite, workload in (("equality", "simple"), ("mixed", "mixed")):
        for variant, (name, mode) in VARIANTS.items():
            times = [sample[workload][variant]["add"] for sample in report["samples"]]
            rows.append((suite, "C++23", CASES[suite], name, mode, "Add one case", BUILDS, *summary(times), *times))

    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="", encoding="utf-8") as output:
        writer = csv.writer(output, lineterminator="\n")
        writer.writerow(COLUMNS)
        writer.writerows(rows)


def read_csv(path: Path) -> dict:
    results = {}
    with path.open(newline="", encoding="utf-8") as source:
        reader = csv.reader(source)
        if next(reader, []) != list(COLUMNS):
            raise ValueError(f"Unexpected columns in {path}")
        for suite, language, cases, name, mode, scenario, builds, *values in reader:
            key = suite, name, mode
            expected = "C++23", str(CASES[suite]), "Add one case", str(BUILDS)
            if key in results or (language, cases, scenario, builds) != expected:
                raise ValueError(f"Unexpected or duplicate result for {key}")

            # Use the individual builds for the marks and check the published summary.
            results[key] = summary(list(map(float, values[3:])))
            if results[key] != tuple(map(float, values[:3])):
                raise ValueError(f"Incorrect median or range for {key}")

    if results.keys() != {(suite, *variant) for suite in CASES for variant in VARIANTS.values()}:
        raise ValueError("Expected both suites for all seven framework variants")
    return results


def plot(results: dict) -> str:
    # Both panels use the same zero baseline, scale and row order.
    scale = 144 / max(high for _, _, high in results.values())
    order = sorted(VARIANTS.values(), key=lambda v: results[("equality", *v)][0])
    panels = (("equality", 234, "5,000 → 5,001 equality tests"), ("mixed", 600, "288 → 289 mixed test executions"))
    heading = "Rebuild time after adding one test case · C++23"
    objective = "Seconds · Lower is better"
    muted = "#415870"

    def values(stats):
        middle, low, high = stats
        return f"{middle:.2f} ({low:.2f}–{high:.2f})"

    description = f"{heading}. Median seconds (min–max) over {BUILDS} rebuilds per result. "
    description += f"{panels[0][2]}, then {panels[1][2]}. "
    for name, mode in order:
        times = " and ".join(values(results[suite, name, mode]) for suite in CASES)
        description += f"{name} ({mode}) {times}. "

    svg = [
        '<svg xmlns="http://www.w3.org/2000/svg" width="960" height="486" viewBox="0 0 960 486"',
        '     font-family="DejaVu Sans, sans-serif" role="img" aria-labelledby="title" '
        'aria-describedby="description setup">',
        f'  <title id="title">{heading} · {objective}</title>',
        f'  <desc id="description">{escape(description.rstrip())}</desc>',
        '  <rect width="960" height="486" rx="12" fill="#f6f8fa"/>',
    ]

    def text(x, y, label, size=16, bold=False, color="#192b3a", align="start"):
        weight = ' font-weight="bold"' if bold else ""
        svg.append(f'  <text x="{x}" y="{y}" text-anchor="{align}" font-size="{size}" fill="{color}"{weight}>'
                   f'{escape(label)}</text>')

    text(22, 33, heading, 21, True)
    text(938, 33, objective, color=muted, align="end")
    text(22, 62, f"{BUILDS} rebuilds per result. Bars show the median. Whiskers show the full range.", color=muted)
    svg.append('  <path d="M22 80H938 M22 144H938 M585 92V387 M22 398H938" stroke="#c9d4df"/>')
    text(22, 132, "Framework", bold=True)
    text(143, 132, "Mode", bold=True)
    for _, x, title in panels:
        text(x, 107, title, 17, True)
        text(x + 220, 132, "Median", 15, True, align="end")
        text(x + 338, 132, "Min–max", 15, True, align="end")

    for i, (name, mode) in enumerate(order):
        y = 166 + i * 35
        color = "#007b68" if name == "gentest" else "#486b90"
        text(22, y + 6, name, 17, name == "gentest")
        text(143, y + 6, mode, color=muted)
        for suite, x, _ in panels:
            middle, low, high = results[suite, name, mode]
            a, b = x + scale * low, x + scale * high
            svg.append(f'  <rect x="{x}" y="{y-9}" width="{middle*scale:.3f}" height="18" rx="3" fill="{color}"/>')
            svg.append(f'  <path d="M{a:.3f} {y}H{b:.3f} M{a:.3f} {y-5}v10 M{b:.3f} {y-5}v10" '
                       'stroke="#122432" stroke-width="1.6"/>')
            text(x + 220, y + 6, f"{middle:.2f} s", bold=True, align="end")
            text(x + 338, y + 6, f"{low:.2f}–{high:.2f}", color=muted, align="end")

    svg.append('  <g id="setup">')
    text(22, 422, "Wall time from starting Ninja through linking. Excludes configuration and test execution.",
         15, color=muted)
    text(22, 444, "Each suite gains one equality test. In gentest, a separate declaration triggers discovery and code generation.",
         15, color=muted)
    text(22, 466, "Release · 8 Ninja jobs · 8 test body files · Installed gentest", 15, color=muted)
    return "\n".join([*svg, "  </g>", "</svg>", ""])


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--report", type=Path, help="Extract add timings from bench_frameworks.py JSON into --csv")
    parser.add_argument("--csv", type=Path, required=True, help="Individual rebuild times to plot")
    parser.add_argument("--svg", type=Path, required=True, help="Output figure")
    args = parser.parse_args()

    try:
        if args.report:
            write_csv(args.csv, json.loads(args.report.read_text(encoding="utf-8")))
        figure = plot(read_csv(args.csv))
        args.svg.parent.mkdir(parents=True, exist_ok=True)
        args.svg.write_text(figure, encoding="utf-8")
    except (KeyError, ValueError, OSError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
