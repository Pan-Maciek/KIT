#!/usr/bin/env bash
# The pre-commit check: build and test both trees, printing only what matters.
#
#   tools/check.sh                 Debug and sanitizer builds + ctest
#   tools/check.sh --bootstrap     first run kitc-next and kitc-promote (updates bootstrap/kitc.kir)
#   tools/check.sh --fast          Debug tree only, for iterating (not enough to commit)
#   tools/check.sh -R REGEX        only the tests matching REGEX (not enough to commit)
#
# Exits non-zero at the first failing step. Full logs are in <build dir>/check-*.log.
# Environment: KIT_CHECK_BUILD (default build), KIT_CHECK_ASAN (default build-asan),
# KIT_CHECK_JOBS (parallel compiles and tests, default half the cores).
set -euo pipefail

cd "$(dirname "$0")/.."
DEBUG=${KIT_CHECK_BUILD:-build}
ASAN=${KIT_CHECK_ASAN:-build-asan}
JOBS=${KIT_CHECK_JOBS:-$(( ($(nproc) + 1) / 2 ))}

# Leave the machine usable: everything below runs at low priority.
renice -n 10 -p $$ >/dev/null
# ASan keeps 256MB of freed memory per process by default; this halves the peak.
export ASAN_OPTIONS="quarantine_size_mb=32:malloc_context_size=5${ASAN_OPTIONS:+:$ASAN_OPTIONS}"

bootstrap=0 fast=0 filter=()
while [ $# -gt 0 ]; do
  case $1 in
    --bootstrap) bootstrap=1 ;;
    --fast) fast=1 ;;
    -R) [ $# -ge 2 ] || { echo "-R needs a regex" >&2; exit 2; }; filter=(-R "$2"); shift ;;
    *) sed -n '2,11p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
  esac
  shift
done

# Two runs in one checkout would overwrite each other's build trees and stage/.
exec 9<tools/check.sh
flock -n 9 || { echo "waiting for another check.sh in this checkout..."; flock 9; }

# run LABEL LOG CMD...: run CMD into LOG; on failure show the interesting lines and exit.
run() {
  local label=$1 log=$2; shift 2
  printf '%-28s' "$label"
  if "$@" >"$log" 2>&1; then
    echo ok
  else
    echo FAILED
    # The first few errors, then ctest's list of everything that failed.
    grep -E -A8 'CMake Error|error:|^FAIL|\*\*\*(Failed|Exception)|runtime error|ERROR: .*Sanitizer' "$log" |
      head -n 40 || tail -n 30 "$log"
    sed -n '/tests passed,/,$p' "$log"
    echo "full log: $log"
    exit 1
  fi
}

# tree DIR NAME CMAKE_ARGS...: configure if needed, build, test.
tree() {
  local dir=$1 name=$2; shift 2
  mkdir -p "$dir"
  [ -f "$dir/CMakeCache.txt" ] || run "$name: configure" "$dir/check-configure.log" cmake -S . -B "$dir" "$@"
  run "$name: build" "$dir/check-build.log" cmake --build "$dir" -j"$JOBS"
  grep -E 'warning:' "$dir/check-build.log" | head -n 20 || true
  run "$name: test" "$dir/check-test.log" ctest --test-dir "$dir" -j"$JOBS" --output-on-failure "${filter[@]}"
  grep -E 'tests passed|No tests were found' "$dir/check-test.log" | sed 's/^/    /' || true
}

if [ $bootstrap = 1 ]; then
  mkdir -p "$DEBUG"
  run "bootstrap: kitc-next" "$DEBUG/check-kitc-next.log" tools/kitc-gen.sh next
  run "bootstrap: kitc-promote" "$DEBUG/check-kitc-promote.log" tools/kitc-gen.sh promote
fi

tree "$DEBUG" debug
[ $fast = 1 ] || tree "$ASAN" asan -DKIT_SANITIZE=ON -DKIT_WERROR=ON
