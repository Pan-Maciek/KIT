#!/usr/bin/env bash
# The pre-commit check: tiered, content-cached build and test across Debug and ASan trees.
#
#   tools/check.sh                 auto-select tier, skipping dedicated GC-stress runs
#   tools/check.sh --full          include GC stress and the whole suite under ASan (still uses cache);
#                                  by default ASan runs only the C++ unit shards and a smoke subset
#   tools/check.sh --no-cache      bypass reading cached passing stamps (still writes on pass)
#   tools/check.sh --bootstrap     first run kitc-next and kitc-promote (implies --full --no-cache)
#   tools/check.sh --fast          Debug tree only, for iterating (not enough to commit)
#   tools/check.sh -R REGEX        only the tests matching REGEX (disables cache)
#
# Faster rebuilds: install ccache and mold (CMake picks them up; -DKIT_FAST_BUILD=OFF disables),
# and use `--fast -R REGEX` while iterating; the full check is for commits.
#
# Exits non-zero at the first failing step. Full logs are in build/logs/ (<tree>-<step>.log).
# Output adapts to the terminal (see tools/lib/ui.sh): live spinner on a TTY, one stable line per
# step otherwise (KIT_UI=plain|tty forces a mode). The last line is `result: ok|FAILED ...`.
# Environment: KIT_CHECK_BUILD (default build), KIT_CHECK_ASAN (default build/asan),
# KIT_CHECK_JOBS (parallel compiles and tests, default: see tools/limits.sh). Runs at low priority.
set -euo pipefail

cd "$(dirname "$0")/.."
DEBUG=${KIT_CHECK_BUILD:-build}
ASAN=${KIT_CHECK_ASAN:-build/asan}
LOGS=${KIT_LOG_DIR:-build/logs}
KIT_JOBS=${KIT_CHECK_JOBS:-${KIT_JOBS:-}}
. tools/limits.sh
. tools/lib/ui.sh
. tools/lib/trees.sh
ui_init
mkdir -p "$LOGS"

case $DEBUG in
  /*) debug_abs=$DEBUG ;;
  *) debug_abs=$PWD/$DEBUG ;;
esac

# ASan keeps 256MB of freed memory per process by default; this halves the peak.
export ASAN_OPTIONS="quarantine_size_mb=32:malloc_context_size=5${ASAN_OPTIONS:+:$ASAN_OPTIONS}"

bootstrap=0 fast=0 full=0 no_cache=0 filter=()
while [ $# -gt 0 ]; do
  case $1 in
    --bootstrap) bootstrap=1; full=1; no_cache=1 ;;
    --full) full=1 ;;
    --no-cache) no_cache=1 ;;
    --fast) fast=1 ;;
    -R) [ $# -ge 2 ] || { echo "-R needs a regex" >&2; exit 2; }; filter=(-R "$2"); shift ;;
    -h|--help) sed -n '2,/^set -/{/^set -/!p;}' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) sed -n '2,/^set -/{/^set -/!p;}' "$0" | sed 's/^# \{0,1\}//' >&2; exit 2 ;;
  esac
  shift
done

# Two runs in one checkout would overwrite each other's build trees, logs and the fixed work
# directories of some tests (unified_cli). Lock with an atomic mkdir (portable, no flock or fd
# inheritance needed); a lock whose pid is gone is stale and gets taken over.
LOCK_DIR=build/.check.lock
mkdir -p build
lock_waited=0
until mkdir "$LOCK_DIR" 2>/dev/null; do
  holder=$(cat "$LOCK_DIR/pid" 2>/dev/null || true)
  if [ -n "$holder" ] && ! kill -0 "$holder" 2>/dev/null; then
    rm -rf "$LOCK_DIR"  # stale: the holder is gone
    continue
  fi
  if [ "$lock_waited" = 0 ]; then
    ui_note "waiting for another check.sh in this checkout (pid ${holder:-?})..."
    lock_waited=1
  fi
  sleep 2
done
echo $$ >"$LOCK_DIR/pid"
trap 'rm -rf "$LOCK_DIR"' EXIT

git_common=$(git rev-parse --git-common-dir 2>/dev/null || true)
if [ -n "$git_common" ]; then
  CACHE_DIR="$git_common/kit-check-cache"
else
  CACHE_DIR="${TMPDIR:-/tmp}/kit-check-cache"
fi
mkdir -p "$CACHE_DIR" 2>/dev/null || { CACHE_DIR="${TMPDIR:-/tmp}/kit-check-cache"; mkdir -p "$CACHE_DIR"; }

now_ms() { ui_now_ms; }
fmt_ms() { ui_fmt_ms "$1"; }

# Local timing history and verified-compiler receipts (tools/iterate.py).
ITERATE="$PWD/tools/iterate.py"
declare -A EXPECTED_MS=()
if [ -f "$ITERATE" ] && command -v python3 >/dev/null 2>&1; then
  while IFS=$'\t' read -r n ms; do
    [ -n "$n" ] && EXPECTED_MS["$n"]=$ms
  done < <(python3 "$ITERATE" expected-map --kind check 2>/dev/null || true)
fi

iterate_record() {  # iterate_record NAME MS [STATUS] [--cached]
  local name=$1 ms=$2 status=${3:-ok}; shift 3 2>/dev/null || shift $#
  [ -f "$ITERATE" ] && command -v python3 >/dev/null 2>&1 || return 0
  python3 "$ITERATE" record --kind check --name "$name" --duration-ms "$ms" --status "$status" "$@" >/dev/null 2>&1 || true
}

total_t0=$(now_ms)

# detect_tier: classify uncommitted/untracked changes vs HEAD into docs-only, kit-only,
# cpp-tests-only, full, or clean.
detect_tier() {
  python3 - <<'PY'
import os, subprocess, sys

try:
    subprocess.check_call(
        ["git", "rev-parse", "--verify", "HEAD"],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    diff_out = subprocess.check_output(["git", "diff", "-z", "--no-renames", "--name-only", "HEAD"])
    untracked_out = subprocess.check_output(["git", "ls-files", "-z", "--others", "--exclude-standard"])
except (subprocess.CalledProcessError, FileNotFoundError):
    print("full")
    sys.exit(0)

paths = set()
for chunk in diff_out.split(b"\0") + untracked_out.split(b"\0"):
    if chunk:
        p = chunk.decode("utf-8", "surrogateescape")
        if p.startswith("./"):
            p = p[2:]
        if p:
            paths.add(p)

if not paths:
    print("clean")
    sys.exit(0)

def is_doc(p):
    base = os.path.basename(p)
    return p.startswith("docs/") or p.endswith(".md") or p == ".gitignore" or base.startswith("LICENSE")

def is_kit_only(p):
    return p.startswith((
        "compiler/",
        "driver/",
        "std/",
        "examples/",
        "templates/",
        "tests/data/",
        "tests/expected/",
        "tests/kit/",
        "tests/language/",
        "tests/verify/",
        "tests/effects/",
        "bootstrap/",
    ))

def is_cpp_test(p):
    return p.startswith("tests/") and p.endswith((".cpp", ".h"))

tier = 0
for p in paths:
    if is_doc(p):
        lvl = 0
    elif is_kit_only(p):
        lvl = 1
    elif is_cpp_test(p):
        lvl = 2
    else:
        lvl = 3
    if lvl > tier:
        tier = lvl

print({0: "docs-only", 1: "kit-only", 2: "cpp-tests-only", 3: "full"}[tier])
PY
}

# compute_scope_hash BUILD_DIR NAME CTEST_ARGS: deterministic SHA-256 over build config + source tree.
compute_scope_hash() {
  local dir=$1 name=$2 ctest_args=$3
  python3 - "$dir" "$name" "$ctest_args" <<'PY'
import hashlib, os, stat, subprocess, sys

build_dir, name, ctest_args = sys.argv[1:4]
cache_path = os.path.join(build_dir, "CMakeCache.txt")

cxx = os.environ.get("CXX", "c++")
cmake_flags = []
wanted_prefixes = (
    "CMAKE_BUILD_TYPE:",
    "KIT_SANITIZE:",
    "KIT_WERROR:",
    "KIT_DEBUG_OPTIMIZE:",
    "KIT_TEST_SHARDS:",
)
if os.path.isfile(cache_path):
    with open(cache_path, "r", encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.rstrip("\n")
            if line.startswith("CMAKE_CXX_COMPILER:") and "=" in line:
                val = line.split("=", 1)[1].strip()
                if val:
                    cxx = val
            elif line.startswith(wanted_prefixes):
                cmake_flags.append(line)
cmake_flags.sort()

try:
    cxx_ver = subprocess.check_output([cxx, "--version"], stderr=subprocess.STDOUT).splitlines()[0]
except (OSError, subprocess.CalledProcessError, IndexError):
    cxx_ver = b"unknown"

h = hashlib.sha256()
h.update(b"name\0" + name.encode("utf-8") + b"\0")
h.update(b"ctest_args\0" + ctest_args.encode("utf-8") + b"\0")
asan_opts = os.environ.get("ASAN_OPTIONS", "") if name == "asan" else ""
h.update(b"asan_options\0" + asan_opts.encode("utf-8") + b"\0")
h.update(b"cxx_ver\0" + cxx_ver + b"\0")
h.update(b"cmake_flags\0" + "\n".join(cmake_flags).encode("utf-8") + b"\0")

try:
    out = subprocess.check_output(
        ["git", "ls-files", "-z", "--cached", "--others", "--exclude-standard"],
        stderr=subprocess.DEVNULL,
    )
    paths = sorted({p.decode("utf-8", "surrogateescape") for p in out.split(b"\0") if p})
except (OSError, subprocess.CalledProcessError):
    paths = []
    for root, dirs, files in os.walk("."):
        dirs[:] = sorted(
            d for d in dirs
            if d not in (".git", "docs", "stage") and not d.startswith("build")
        )
        for fn in files:
            rel = os.path.relpath(os.path.join(root, fn), ".")
            paths.append(rel.replace(os.sep, "/"))
    paths.sort()

for p in paths:
    if p.startswith("./"):
        p = p[2:]
    # Scripts that only drive builds and checks never change what a test exercises
    # (tools/gen_op_table.py and tools/fetch-llvm.sh etc. still count).
    if (
        p.startswith("docs/")
        or p.startswith(("tools/lib/", "tools/iterate/", ".githooks/"))
        or p in (
            "Makefile", "tools/check.sh", "tools/build.sh", "tools/kitc-gen.sh", "tools/limits.sh",
            "tools/iterate.py", "tools/check_docs.py", "tools/install-git-hooks.sh", "tools/lsp_bench.py",
        )
        or p.endswith(".md")
        or p.split("/")[0].startswith("build")
        or p.startswith("stage/")
    ):
        continue
    h.update(b"path\0" + p.encode("utf-8", "surrogateescape") + b"\0")
    try:
        st = os.lstat(p)
    except FileNotFoundError:
        h.update(b"MISSING\0")
        continue
    if stat.S_ISLNK(st.st_mode):
        h.update(b"LNK\0" + os.readlink(p).encode("utf-8", "surrogateescape") + b"\0")
    elif stat.S_ISREG(st.st_mode):
        ex = b"1" if (st.st_mode & 0o111) else b"0"
        with open(p, "rb") as f:
            data = f.read()
        h.update(b"FILE\0" + ex + str(len(data)).encode() + b"\0" + data + b"\0")
    else:
        h.update(b"OTHER\0")

print(h.hexdigest())
PY
}

prune_cache() {
  python3 - "$CACHE_DIR" <<'PY'
import os, sys
d = sys.argv[1]
try:
    stamps = [os.path.join(d, f) for f in os.listdir(d) if f.endswith(".ok")]
    stamps.sort(key=lambda p: os.stat(p).st_mtime, reverse=True)
    for old in stamps[50:]:
        try:
            os.remove(old)
        except OSError:
            pass
except OSError:
    pass
PY
}

# run LABEL LOG CMD...: run CMD into LOG; on failure show the interesting lines and exit.
run() {
  local label=$1 log=$2; shift 2
  # Focused -R runs are separate metrics from the full suite.
  local metric=$label
  if [ ${#filter[@]} -gt 0 ]; then metric="$label [filtered]"; fi
  UI_EXPECT_MS=${EXPECTED_MS["$metric"]:-}
  if ui_run "$label" "$log" "$@"; then
    iterate_record "$metric" "$UI_LAST_MS" ok
  else
    iterate_record "$metric" "$UI_LAST_MS" failed
    ui_result FAILED "$label"
    exit 1
  fi
}

# Build warnings are worth seeing even when the build passed.
show_warnings() {
  local n
  n=$(grep -a -c 'warning:' "$1" 2>/dev/null || true)
  if [ "${n:-0}" -gt 0 ]; then
    ui_warn "$n compiler warning(s) in $1"
    grep -a -E 'warning:' "$1" | head -n 10 | sed 's/^/    /'
  fi
}

# tree DIR NAME CTEST_ARGS CMAKE_ARGS...: configure if needed, build, test (with content-addressed cache).
# The sanitizer tree skips the bootstrap-labelled tests (minutes under ASan; the Debug tree covers them).
tree() {
  local dir=$1 name=$2 ctest_args=$3; shift 3
  mkdir -p "$dir"
  local need_cfg=0
  if kit_needs_configure "$dir"; then
    need_cfg=1
  elif [[ "$*" == *KIT_PREBUILT_KIMG_DIR* ]] && \
       grep -q KIT_PREBUILT_KIMG_DIR CMakeLists.txt cmake/build_kit.cmake 2>/dev/null && \
       ! grep -q '^KIT_PREBUILT_KIMG_DIR:' "$dir/CMakeCache.txt"; then
    need_cfg=1
  fi
  [ "$need_cfg" = 0 ] || KIT_RUN=run kit_configure "$dir" "$name: configure" "$LOGS/$name-configure.log" "$@"
  # Reuse a compiler whose exact sources/config were already verified for a
  # commit, then let CMake incrementally build whatever else changed (kitrt/C++).
  if [ "$no_cache" = 0 ] && [ -f "$ITERATE" ] && command -v python3 >/dev/null 2>&1; then
    python3 "$ITERATE" restore-compiler --build-dir "$dir" --quiet >/dev/null 2>&1 || true
  fi
  KIT_RUN=run kit_build "$dir" "$name: build" "$LOGS/$name-build.log"
  show_warnings "$LOGS/$name-build.log"

  local ctest_arr=()
  if [ -n "$ctest_args" ]; then
    read -ra ctest_arr <<< "$ctest_args"
  fi

  local scope_hash="" stamp=""
  if [ ${#filter[@]} -eq 0 ]; then
    scope_hash=$(compute_scope_hash "$dir" "$name" "$ctest_args")
    stamp="$CACHE_DIR/${name}-${scope_hash}.ok"
    if [ "$no_cache" = 0 ] && [ -f "$stamp" ] && [ -x "$dir/kit" ] && [ -x "$dir/kit_tests" ]; then
      touch "$stamp" 2>/dev/null || true
      ui_cached "$name: test" "passed before for identical sources (${scope_hash:0:12})"
      iterate_record "$name: test" 0 ok --cached
      return 0
    fi
  fi

  run "$name: test" "$LOGS/$name-test.log" ctest --test-dir "$dir" -j"$JOBS" --output-on-failure --no-tests=error ${ctest_arr[@]+"${ctest_arr[@]}"} ${filter[@]+"${filter[@]}"}
  grep -a -E 'tests passed|No tests were found' "$LOGS/$name-test.log" | sed 's/^/    /' || true

  if [ ${#filter[@]} -eq 0 ] && grep -a -q 'tests passed' "$LOGS/$name-test.log"; then
    {
      date -u '+%Y-%m-%dT%H:%M:%SZ'
      grep -a -E 'tests passed' "$LOGS/$name-test.log" || true
    } > "$stamp.tmp" && mv -f "$stamp.tmp" "$stamp"
    prune_cache
    # Remember that this exact source/config was built and verified, and keep
    # the retired compiler binaries locally so switching commits is cheap.
    if [ -f "$ITERATE" ] && command -v python3 >/dev/null 2>&1; then
      python3 "$ITERATE" archive-compiler --build-dir "$dir"         --meta "{\"tier\":\"$name\",\"stamp\":\"$scope_hash\"}" >/dev/null 2>&1 || true
    fi
  fi
}

# The sanitizer tree exists to check the C++ runtime, GC and JIT helpers: the unit shards plus a few
# end-to-end programs run through kitrt. The `.kit` project/CLI/diagnostics tests spend their time in
# the compiler (already run by the Debug tree), so they only run under ASan with --full.
asan_smoke='^(verifier|effects|driver|project_check_compiler|example_k_fib|example_arrays|example_strings)$'
asan_ctest_args="-LE bootstrap"

if [ $bootstrap = 1 ]; then
  ui_head "check: tier=full (bootstrap + debug full + asan full)"
elif [ $full = 1 ]; then
  ui_head "check: tier=full (debug full + asan full)"
elif [ $fast = 1 ] || [ ${#filter[@]} -gt 0 ]; then
  :
else
  tier=$(detect_tier)
  case $tier in
    docs-only)
      ui_head "check: tier=docs-only"
      run "docs: check" "$LOGS/docs-check.log" python3 tools/check_docs.py
      ui_result ok "docs-only (no code or test changes)"
      exit 0
      ;;
    kit-only)
      ui_head "check: tier=kit-only (debug + asan smoke)"
      asan_ctest_args="-R $asan_smoke"
      ;;
    cpp-tests-only)
      ui_head "check: tier=cpp-tests-only (debug + asan unit shards)"
      asan_ctest_args="-R ^kit_tests"
      ;;
    clean|full)
      ui_head "check: tier=full (debug + asan unit shards and smoke; --full for all of asan)"
      asan_ctest_args="-R ^(kit_tests_shard[0-9]+|${asan_smoke#^(}"
      ;;
  esac
fi

if [ $bootstrap = 1 ]; then
  run "bootstrap: kitc-next" "$LOGS/kitc-next.log" tools/kitc-gen.sh next
  run "bootstrap: kitc-promote" "$LOGS/kitc-promote.log" tools/kitc-gen.sh promote
fi

# Keep ordinary tests (including their internal GC assertions). The separate
# stress reruns are opt-in. Include the exclusion in each cached scope.
debug_ctest_args=""
if [ "$full" = 0 ] && [[ "${filter[1]:-}" != *gc_stress* ]]; then
  ui_note "skipping dedicated GC stress tests (use --full to include)"
  debug_ctest_args="-E gc_stress"
  asan_ctest_args+=" -E gc_stress"
fi
tree "$DEBUG" debug "$debug_ctest_args"
[ $fast = 1 ] || tree "$ASAN" asan "$asan_ctest_args" -DKIT_SANITIZE=ON -DKIT_WERROR=ON -DKIT_PREBUILT_KIMG_DIR="$debug_abs"

total_ms=$(( $(now_ms) - total_t0 ))
total_metric="check: total"
if [ ${#filter[@]} -gt 0 ]; then total_metric="check: total [filtered]"; fi
iterate_record "$total_metric" "$total_ms" ok
expected_total=${EXPECTED_MS["$total_metric"]:-}
total_hint=""
[ -n "$expected_total" ] && total_hint="expected $(fmt_ms "$expected_total")"
ui_result ok "${total_hint:+$total_hint; }logs in $LOGS"
