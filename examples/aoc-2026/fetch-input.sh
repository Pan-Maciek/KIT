#!/usr/bin/env bash
# Download an Advent of Code puzzle input into inputs/dayNN.txt.
#   AOC_SESSION='...' ./fetch-input.sh 1
#   AOC_SESSION='...' ./fetch-input.sh 1 --force
# AOC_YEAR overrides the default year (2026).
set -euo pipefail

usage() {
    echo "usage: AOC_SESSION=... $0 DAY [--force]" >&2
    exit 2
}

force=0
day=""
for arg in "$@"; do
    case "$arg" in
        --force) force=1 ;;
        --help|-h) usage ;;
        -*) usage ;;
        *)
            if [[ -n "$day" ]]; then usage; fi
            day="$arg"
            ;;
    esac
done
if [[ ! "$day" =~ ^[0-9]+$ ]] || (( day < 1 || day > 25 )); then
    echo "day must be between 1 and 25" >&2
    exit 2
fi
if [[ -z "${AOC_SESSION:-}" ]]; then
    echo "AOC_SESSION is not set (use the session cookie from adventofcode.com)" >&2
    exit 1
fi

year="${AOC_YEAR:-2026}"
dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
file="$dir/inputs/day$(printf '%02d' "$day").txt"
mkdir -p "$dir/inputs"

if [[ -s "$file" && "$force" -eq 0 ]]; then
    echo "using cached $file" >&2
    exit 0
fi

tmp="$(mktemp "$dir/inputs/.day${day}.XXXXXX")"
trap 'rm -f "$tmp"' EXIT
curl -fsS --retry 2 \
    -H "Cookie: session=$AOC_SESSION" \
    "https://adventofcode.com/$year/day/$day/input" \
    -o "$tmp"
if [[ ! -s "$tmp" ]]; then
    echo "downloaded input is empty" >&2
    exit 1
fi
mv "$tmp" "$file"
trap - EXIT
echo "saved $file" >&2
