#!/usr/bin/env bash
# Verify every Advent of Code solution in this directory.
#   ./verify.sh          # all dayNN.kit files
#   ./verify.sh 1 2      # selected days
#
# For each dayNN.kit it runs every tests/dayNN/*.in case and compares stdout with
# the matching .out file. If inputs/dayNN.txt exists, it also checks stdout
# against answers/dayNN.txt.
set -euo pipefail

usage() {
    echo "usage: $0 [DAY...]" >&2
    exit 2
}

dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$dir/../.." && pwd)"
kit="${KIT:-$repo/build/kit}"

if [[ ! -x "$kit" ]]; then
    if command -v kit >/dev/null 2>&1; then
        kit="$(command -v kit)"
    else
        echo "kit executable not found (build it or set KIT=/path/to/kit)" >&2
        exit 1
    fi
fi

shopt -s nullglob
programs=("$dir"/day[0-9][0-9].kit)
if (( ${#programs[@]} == 0 )); then
    echo "no dayNN.kit solutions found in $dir" >&2
    exit 1
fi

days=()
if (( $# == 0 )); then
    for program in "${programs[@]}"; do
        base="$(basename "$program" .kit)"
        days+=("${base#day}")
    done
else
    for arg in "$@"; do
        if [[ ! "$arg" =~ ^[0-9]+$ ]] || (( 10#$arg < 1 || 10#$arg > 25 )); then
            echo "invalid day: $arg" >&2
            usage
        fi
        day="$(printf '%02d' "$((10#$arg))")"
        if [[ ! -f "$dir/day$day.kit" ]]; then
            echo "missing solution: day$day.kit" >&2
            exit 1
        fi
        days+=("$day")
    done
fi

tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
checks=0

run_case() {
    local day="$1"
    local input="$2"
    local expected="$3"
    local label="$4"
    local actual="$tmp/actual"
    local stderr="$tmp/stderr"

    if ! "$kit" run "$dir/day$day.kit" < "$input" > "$actual" 2> "$stderr"; then
        echo "FAIL day$day $label (program failed)" >&2
        cat "$stderr" >&2
        return 1
    fi
    if ! diff -u -- "$expected" "$actual"; then
        echo "FAIL day$day $label (output differs)" >&2
        return 1
    fi
    echo "PASS day$day $label"
    checks=$((checks + 1))
}

failed=0
for day in "${days[@]}"; do
    test_dir="$dir/tests/day$day"
    cases=("$test_dir"/*.in)
    if (( ${#cases[@]} == 0 )); then
        echo "FAIL day$day (no example tests in tests/day$day/*.in)" >&2
        failed=1
        continue
    fi
    for input in "${cases[@]}"; do
        name="$(basename "$input" .in)"
        expected="${input%.in}.out"
        if [[ ! -f "$expected" ]]; then
            echo "FAIL day$day $name (missing ${expected#$dir/})" >&2
            failed=1
            continue
        fi
        run_case "$day" "$input" "$expected" "$name" || failed=1
    done

    full_input="$dir/inputs/day$day.txt"
    if [[ -f "$full_input" ]]; then
        answer="$dir/answers/day$day.txt"
        if [[ ! -f "$answer" ]]; then
            echo "FAIL day$day input (missing answers/day$day.txt)" >&2
            failed=1
            continue
        fi
        run_case "$day" "$full_input" "$answer" "input" || failed=1
    fi
done

if (( failed )); then
    echo "Verification failed." >&2
    exit 1
fi
echo "All $checks checks passed across ${#days[@]} day(s)."
