#!/usr/bin/env bash
# Precondition gate before switching the default image encoder to Kit (Step 9).
#
# Checks:
#   1. Kit encode overhead on `kitc` itself is <= 2x C++ parse+save (in Release).
#   2. `tools/check.sh --kimg` passes on both Debug (incl. self_host_bootstrap)
#      and ASan for N consecutive runs (default 3).
#
# Usage:
#   tools/kimg_gate.sh [--runs N]
set -euo pipefail

cd "$(dirname "$0")/.."
RUNS=3
while [ $# -gt 0 ]; do
  case $1 in
    --runs) [ $# -ge 2 ] || { echo "--runs needs an integer" >&2; exit 2; }; RUNS=$2; shift ;;
    *) sed -n '2,10p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
  esac
  shift
done

REL=${KIT_GATE_BUILD:-build-rel}
JOBS=${KIT_CHECK_JOBS:-$(nproc)}
[ -f "$REL/CMakeCache.txt" ] || cmake -S . -B "$REL" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$REL" -j"$JOBS" --target kit >/dev/null

KIT="$REL/kit"
KITC="$REL/kitc.kimg"
STD=(); for f in std/*.k; do STD+=(--std "$f"); done
SRCS=()
while IFS= read -r line || [ -n "$line" ]; do
  line=${line%$'\r'}
  line="${line#"${line%%[![:space:]]*}"}"
  line="${line%"${line##*[![:space:]]}"}"
  [ -z "$line" ] && continue
  SRCS+=("compiler/$line")
done < compiler/sources.txt
SRCS+=(driver/src/*.k)

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

median3() {
  local a b c
  a=$("$@")
  b=$("$@")
  c=$("$@")
  printf '%s\n%s\n%s\n' "$a" "$b" "$c" | sort -n | sed -n '2p'
}

time_cmd() {
  local t0 t1
  t0=$(date +%s.%N)
  "$@" >/dev/null
  t1=$(date +%s.%N)
  awk -v a="$t0" -v b="$t1" 'BEGIN { printf "%.4f\n", b - a }'
}

echo "==> Benchmark on kitc itself ($REL)"
t_kir=$(median3 time_cmd "$KIT" run "$KITC" -- "${STD[@]}" --external std "${SRCS[@]}" -o "$TMP/kitc.kir")
t_both=$(median3 time_cmd "$KIT" run "$KITC" -- "${STD[@]}" --external std "${SRCS[@]}" --emit-kimg "$TMP/kitc.kit.kimg" --part -o "$TMP/kitc2.kir")
t_cpp=$(median3 time_cmd "$KIT" build --part "$TMP/kitc.kir" -o "$TMP/kitc.cpp.kimg")
cmp "$TMP/kitc.kit.kimg" "$TMP/kitc.cpp.kimg"

t_enc=$(awk -v b="$t_both" -v k="$t_kir" 'BEGIN { d = b - k; if (d < 0) d = 0; printf "%.4f", d }')
ratio=$(awk -v e="$t_enc" -v c="$t_cpp" 'BEGIN { printf "%.2f", (c > 0 ? e / c : 0) }')
printf '    kit .kir only:      %ss\n' "$t_kir"
printf '    kit .kir + .kimg:   %ss (encode delta ~%ss)\n' "$t_both" "$t_enc"
printf '    c++ parse + save:   %ss\n' "$t_cpp"
printf '    ratio (enc / c++):  %sx (gate <= 2.00x)\n' "$ratio"

awk -v e="$t_enc" -v c="$t_cpp" 'BEGIN { exit !(e <= 2.0 * c) }' || {
  echo "ERROR: Kit encode overhead exceeds 2x C++ parse+save" >&2
  exit 1
}

for run in $(seq 1 "$RUNS"); do
  echo "==> Gate run $run/$RUNS: tools/check.sh --kimg"
  tools/check.sh --kimg
done

echo "==> kimg gate PASSED ($RUNS consecutive runs, ratio ${ratio}x)"
