#!/usr/bin/env python3
"""Copy the cbor_tags headers that the runtime needs into third_party/.

The include directory, the namespace and the macros get names of their own, so a test program can use
any version of cbor_tags beside this copy.
"""

from __future__ import annotations

import argparse
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

REPOSITORY = "https://github.com/jkammerland/cbor_tags"
ROOT = Path(__file__).resolve().parents[1]
VENDORED = ROOT / "third_party" / "cbor_tags"
LICENSES = ROOT / "third_party" / "licenses"

# The headers that src/team/wire.cpp includes. Whatever they include is copied too.
ENTRY_HEADERS = ("cbor_decoder.h", "cbor_encoder.h")
CONFIG_HEADER = "cbor_tags_config.h"
PRIVATE_NAME = "gentest_private_cbor"

INCLUDE = re.compile(r'^\s*#\s*include\s*["<]([^">]+)[">]', re.MULTILINE)
RENAMES = (
    (re.compile(r'(?<=["<])cbor_tags/'), f"{PRIVATE_NAME}/"),
    (re.compile(r"\bcbor\b(?!\.h)"), PRIVATE_NAME),
    (re.compile(r"\bCBOR_(?=TAGS_)"), f"{PRIVATE_NAME.upper()}_"),
)
NOTICE_COMMIT = re.compile(r"(- cbor_tags \([^)]+\), commit\s+)[0-9a-f]{40}")
UPSTREAM_NAMES = re.compile(r"\bcbor_tags/|\bcbor\b(?!\.h)|\bCBOR_\w+")


def upstream_names(text: str) -> list[str]:
    """Names in a header that another copy of cbor_tags has as well."""
    return sorted(set(UPSTREAM_NAMES.findall(text)))


def renamed(text: str) -> str:
    for pattern, replacement in RENAMES:
        text = pattern.sub(replacement, text)
    return text


def configured(template: str) -> str:
    """The configuration header with every option off."""
    return re.sub(r"^#cmakedefine01 (\w+)$", r"#define \1 0", template, flags=re.MULTILINE)


def headers(source: Path) -> dict[str, str]:
    """The entry headers and everything they include, by path below include/cbor_tags."""
    include = source / "include" / "cbor_tags"
    found: dict[str, str] = {}
    pending = list(ENTRY_HEADERS)
    while pending:
        name = pending.pop()
        if name in found:
            continue

        if name == CONFIG_HEADER:
            text = configured((source / f"{CONFIG_HEADER}.in").read_text(encoding="utf-8"))
        else:
            text = (include / name).read_text(encoding="utf-8")
        found[name] = text

        # A header names the others from the include directory or from its own.
        for included in INCLUDE.findall(text):
            beside = Path(name).parent / included
            if included.startswith("cbor_tags/"):
                pending.append(included.removeprefix("cbor_tags/"))
            elif (include / beside).is_file():
                pending.append(beside.as_posix())
    return found


def git(source: Path, *arguments: str) -> str:
    return subprocess.run(("git", "-C", str(source), *arguments), check=True, capture_output=True, text=True).stdout.strip()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ref", help="tag, branch or full commit of cbor_tags")
    ref = parser.parse_args().ref

    with tempfile.TemporaryDirectory(prefix="gentest-cbor-tags.") as temporary:
        # Fetching one ref works the same for tags, branches and full commit hashes.
        source = Path(temporary)
        git(source, "init", "--quiet")
        git(source, "fetch", "--quiet", "--depth", "1", f"{REPOSITORY}.git", ref)
        git(source, "checkout", "--quiet", "FETCH_HEAD")
        commit = git(source, "rev-parse", "HEAD")

        copied = {name: renamed(text) for name, text in headers(source).items()}
        for name, text in copied.items():
            if left := upstream_names(text):
                raise SystemExit(f"{name} still has names of the original: {', '.join(left)}")

        license_text = (source / "LICENSE").read_text(encoding="utf-8")

    notice = LICENSES / "NOTICE.txt"
    notice_text, replaced = NOTICE_COMMIT.subn(rf"\g<1>{commit}", notice.read_text(encoding="utf-8"))
    if replaced != 1:
        raise SystemExit(f"{notice} doesn't name the commit of cbor_tags")

    # Nothing has changed so far, so a failure above leaves the old copy as it was.
    include = VENDORED / "include"
    shutil.rmtree(include, ignore_errors=True)
    for name, text in copied.items():
        path = include / PRIVATE_NAME / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8", newline="\n")
    (LICENSES / "cbor_tags-MIT.txt").write_text(license_text, encoding="utf-8", newline="\n")
    notice.write_text(notice_text, encoding="utf-8", newline="\n")

    # The ref, then the exact commit it named when vendored.
    (VENDORED / "VENDORED_TAG.txt").write_text(f"{ref}\n{commit}\n", encoding="utf-8", newline="\n")
    (VENDORED / "README.md").write_text(
        f"""The part of cbor_tags that the gentest runtime needs, from {ref} at commit {commit}.

Source repository:
{REPOSITORY}

Only `src/team/wire.cpp` includes these headers, and they aren't installed. Their include directory,
namespace and macros are renamed to `{PRIVATE_NAME}`, so a test program can use any version of
cbor_tags itself. Don't edit them. Update them with:

  python3 scripts/update_cbor_tags.py <tag, branch or full commit>
""",
        encoding="utf-8",
        newline="\n",
    )
    print(f"Copied {len(copied)} headers of cbor_tags {ref} ({commit})")


if __name__ == "__main__":
    main()
