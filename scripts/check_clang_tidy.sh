#!/usr/bin/env bash

set -euo pipefail

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd -- "${script_dir}/.." && pwd)"
build_dir="${1:-build/debug-system}"
mode="${2:-check}"

# Reject stale tools before code generation or compilation starts.
clang_tidy_bin="$(python3 "${script_dir}/llvm_tools.py" resolve clang-tidy "${CLANG_TIDY_BIN:-}")"

if [[ "${build_dir}" != /* ]]; then
    build_dir="${repo_root}/${build_dir}"
fi

if [ ! -f "${build_dir}/compile_commands.json" ]; then
    echo "clang-tidy check requires ${build_dir}/compile_commands.json" >&2
    exit 1
fi

default_jobs() {
    local jobs=""
    if command -v getconf >/dev/null 2>&1; then
        jobs="$(getconf _NPROCESSORS_ONLN 2>/dev/null || true)"
    fi
    if ! [[ "${jobs}" =~ ^[1-9][0-9]*$ ]] && command -v sysctl >/dev/null 2>&1; then
        jobs="$(sysctl -n hw.logicalcpu 2>/dev/null || true)"
    fi
    if ! [[ "${jobs}" =~ ^[1-9][0-9]*$ ]]; then
        jobs="$(python3 - <<'PY'
import os

print(os.cpu_count() or 1)
PY
)"
    fi
    if ! [[ "${jobs}" =~ ^[1-9][0-9]*$ ]]; then
        jobs=1
    fi
    printf '%s\n' "${jobs}"
}

jobs="${CLANG_TIDY_JOBS:-$(default_jobs)}"

tidy_compdb_dir="$(mktemp -d "${build_dir}/clang-tidy.XXXXXX")"
trap 'rm -rf "${tidy_compdb_dir}"' EXIT
tidy_compdb="${tidy_compdb_dir}/compile_commands.json"

# Write each Python-produced list to a file before reading it: process
# substitution would discard a failing exit status and lint nothing.
generated_target_list="${tidy_compdb_dir}/generated_targets.txt"
python3 - "${build_dir}/compile_commands.json" > "${generated_target_list}" <<'PY'
import json
import pathlib
import re
import shlex
import sys

compile_commands_path = pathlib.Path(sys.argv[1]).resolve()
compile_commands = json.loads(compile_commands_path.read_text())
build_root = compile_commands_path.parent.resolve()
generated_root = (build_root / "tests" / "generated").resolve()
target_re = re.compile(r'(?:^|[\\/])CMakeFiles[\\/](.+?)\.dir(?:[\\/]|$)')

def argv_for_entry(entry):
    argv = entry.get("arguments")
    if isinstance(argv, list):
        return [str(arg) for arg in argv]
    command = entry.get("command", "")
    if not isinstance(command, str) or not command:
        return []
    return shlex.split(command)

def target_match(entry):
    match = target_re.search(entry.get("output", ""))
    if match:
        return match
    for arg in argv_for_entry(entry):
        match = target_re.search(arg)
        if match:
            return match
    return None

seen = set()
for entry in compile_commands:
    file_path = pathlib.Path(entry.get("file", "")).resolve()
    if not str(file_path).startswith(str(generated_root)):
        continue
    match = target_match(entry)
    if not match:
        continue
    target = match.group(1)
    if target in seen:
        continue
    seen.add(target)
    print(target)
PY
materialize_generated_targets=()
while IFS= read -r target_name; do
    materialize_generated_targets+=("${target_name}")
done < "${generated_target_list}"

if [ "${#materialize_generated_targets[@]}" -ne 0 ]; then
    echo "clang-tidy: materializing generated targets: ${materialize_generated_targets[*]}"
    cmake --build "${build_dir}" --parallel "${jobs}" --target "${materialize_generated_targets[@]}"
fi

tidy_file_list="${tidy_compdb_dir}/tidy_files.txt"
python3 - "${repo_root}" "${build_dir}/compile_commands.json" "${tidy_compdb}" > "${tidy_file_list}" <<'PY'
import json
import pathlib
import sys

repo_root = pathlib.Path(sys.argv[1]).resolve()
compile_commands_path = pathlib.Path(sys.argv[2])
output_path = pathlib.Path(sys.argv[3])
compile_commands = json.loads(compile_commands_path.read_text())

allowed_prefixes = ("include/", "src/", "tools/", "tests/", "examples/async/", "experimental/harness/")
allowed_suffixes = (".c", ".cc", ".cpp", ".cxx", ".cu", ".c++", ".cppm", ".ixx", ".mpp")

def repo_rel(path: pathlib.Path):
    try:
        rel = path.resolve().relative_to(repo_root).as_posix()
    except Exception:
        return None
    if not rel.startswith(allowed_prefixes):
        return None
    if not rel.endswith(allowed_suffixes):
        return None
    if rel.startswith("tests/generated/"):
        return None
    return rel

seen = {}

for entry in compile_commands:
    file_path = pathlib.Path(entry["file"]).resolve()
    rel = repo_rel(file_path)
    if rel is None:
        continue
    seen.setdefault(rel, entry)

output_path.write_text(json.dumps([seen[key] for key in sorted(seen)], indent = 2))
for rel in sorted(seen):
    print(rel)
PY
tidy_files=()
while IFS= read -r tidy_file; do
    tidy_files+=("${tidy_file}")
done < "${tidy_file_list}"

# A lint gate that finds nothing to lint is misconfigured, not clean.
if [ "${#tidy_files[@]}" -eq 0 ]; then
    echo "No clang-tidy translation units found in ${build_dir}/compile_commands.json." >&2
    exit 1
fi

# The filter names every tracked file, which can exceed the size limit of one
# argument, so clang-tidy reads it from a response file.
line_filter_file="${tidy_compdb_dir}/line_filter.rsp"
python3 - "${repo_root}" > "${line_filter_file}" <<'PY'
import json
import pathlib
import re
import subprocess
import sys

repo_root = pathlib.Path(sys.argv[1]).resolve()
suffixes = (".c", ".cc", ".cpp", ".cxx", ".cu", ".c++", ".h", ".hh", ".hpp", ".hxx", ".h++", ".ipp", ".inl", ".cppm", ".ixx", ".mpp")
roots = ("include", "src", "tests", "tools", "examples/async", "experimental/harness")

def filesystem_repo_files():
    files = []
    for root_name in roots:
        root = repo_root / root_name
        if not root.exists():
            continue
        for path in root.rglob("*"):
            if not path.is_file():
                continue
            rel = path.relative_to(repo_root).as_posix()
            if rel.startswith("tests/generated/"):
                continue
            if rel.endswith(suffixes):
                files.append(rel)
    return sorted(files)

try:
    tracked = subprocess.check_output(
        [
            "git",
            "-c",
            f"safe.directory={repo_root}",
            "-C",
            str(repo_root),
            "ls-files",
            "--",
            *roots,
        ],
        text = True,
    ).splitlines()
except (FileNotFoundError, subprocess.CalledProcessError):
    tracked = filesystem_repo_files()

entries = []
for rel in tracked:
    if not rel.endswith(suffixes):
        continue
    entries.append({"name": str(repo_root / rel), "lines": [[1, 999999]]})
line_filter = json.dumps(entries, separators = (",", ":"))
print("--line-filter=" + re.sub(r'([\\\'"\s])', r"\\\1", line_filter))
PY

normal_files=()
module_files=()
for tidy_file in "${tidy_files[@]}"; do
    case "${tidy_file}" in
    *.cppm | *.ixx | *.mpp) module_files+=("${tidy_file}") ;;
    *) normal_files+=("${tidy_file}") ;;
    esac
done

args=(
    -p "${tidy_compdb_dir}"
    --quiet
    "--header-filter=^${repo_root}/(src|include|tests|tools|examples/async|experimental/harness)/"
    --exclude-header-filter='.*/(third_party|tests/generated)/.*'
)

if [ "${mode}" = "fix" ]; then
    args+=(--fix --format-style=file)
else
    args+=(--warnings-as-errors='*')
fi

cd "${repo_root}"
"${clang_tidy_bin}" --version
echo "clang-tidy: checking ${#tidy_files[@]} file(s)"
export CLANG_TIDY_BIN="${clang_tidy_bin}"
export MODE="${mode}"
export REPO_ROOT="${repo_root}"
export TIDY_COMPDB_DIR="${tidy_compdb_dir}"
export HEADER_FILTER_REGEX="^${repo_root}/(src|include|tests|tools|examples/async|experimental/harness)/"
export LINE_FILTER_FILE="${line_filter_file}"
run_normal_tidy_file() {
    local source_file="$1"
    if [ "${MODE}" = "fix" ]; then
        exec "${CLANG_TIDY_BIN}" \
            -p "${TIDY_COMPDB_DIR}" \
            --quiet \
            --header-filter="${HEADER_FILTER_REGEX}" \
            --exclude-header-filter='.*/(third_party|tests/generated)/.*' \
            --fix \
            --format-style=file \
            "@${LINE_FILTER_FILE}" \
            "${source_file}"
    fi
    exec "${CLANG_TIDY_BIN}" \
        -p "${TIDY_COMPDB_DIR}" \
        --quiet \
        --header-filter="${HEADER_FILTER_REGEX}" \
        --exclude-header-filter='.*/(third_party|tests/generated)/.*' \
        --warnings-as-errors=* \
        "@${LINE_FILTER_FILE}" \
        "${source_file}"
}
if [ "${#normal_files[@]}" -ne 0 ]; then
    normal_jobs="${jobs}"
    if [ "${mode}" = "fix" ]; then
        normal_jobs=1
    fi
    pids=()
    for source_file in "${normal_files[@]}"; do
        run_normal_tidy_file "${source_file}" &
        pids+=("$!")
        if [ "${#pids[@]}" -ge "${normal_jobs}" ]; then
            for pid in "${pids[@]}"; do
                wait "${pid}"
            done
            pids=()
        fi
    done
    for pid in "${pids[@]}"; do
        wait "${pid}"
    done
fi

run_module_tidy() {
    local module_file="$1"
    local module_arg_list="${tidy_compdb_dir}/module_args.txt"
    python3 - "${repo_root}" "${tidy_compdb}" "${module_file}" > "${module_arg_list}" <<'PY'
import json
import pathlib
import shlex
import sys

repo_root = pathlib.Path(sys.argv[1]).resolve()
compile_commands = json.loads(pathlib.Path(sys.argv[2]).read_text())
target = sys.argv[3]
target_path = (repo_root / target).resolve()

for entry in compile_commands:
    file_path = pathlib.Path(entry["file"]).resolve()
    if file_path != target_path:
        continue
    argv = entry.get("arguments")
    if argv is None:
        argv = shlex.split(entry["command"])
    filtered = []
    skip_next = False
    output_path = None
    for index, arg in enumerate(argv):
        if index == 0:
            continue
        if skip_next:
            skip_next = False
            continue
        if arg in ("-o", "-MF", "-MT", "-MQ"):
            skip_next = True
            continue
        if arg in ("-c", "-MD", "-MMD", "-fmodules-ts"):
            continue
        if arg == str(target_path):
            continue
        if arg.startswith(("-o", "-MF", "-MT", "-MQ", "-fdeps-format=", "-fmodule-mapper=")):
            continue
        filtered.append(arg)
    for arg in filtered:
        print(arg)
    break
else:
    raise SystemExit(f"missing compile command for {target}")
PY
    module_args=()
    while IFS= read -r module_arg; do
        module_args+=("${module_arg}")
    done < "${module_arg_list}"
    "${clang_tidy_bin}" "${args[@]}" "@${LINE_FILTER_FILE}" "${module_file}" -- "${module_args[@]}"
}

for module_file in "${module_files[@]}"; do
    run_module_tidy "${module_file}"
done
