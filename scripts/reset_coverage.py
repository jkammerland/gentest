"""Discard coverage recorded while building the instrumented tools."""
from pathlib import Path
import shutil
import sys


def reset(build: Path) -> None:
    if not (build / "CMakeCache.txt").is_file():
        raise ValueError(f"Expected a CMake build directory at {build}")
    for counter in build.rglob("*.gcda"):
        counter.unlink()

    report = build / "coverage-report"
    if report.exists():
        shutil.rmtree(report)


if __name__ == "__main__":
    reset(Path(sys.argv[1]))
