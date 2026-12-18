#!/usr/bin/env bash
# Generations of the self-hosted `kit` executable as self-contained binaries.
#
#   tools/kitc-gen.sh next       build the next generation with the current one, verify it, promote it
#   tools/kitc-gen.sh seed       (re)create generation 0 from bootstrap/kit.kimg
#   tools/kitc-gen.sh promote    copy the current generation's image to bootstrap/kit.kimg
#   tools/kitc-gen.sh rollback   make the previous generation current again
#   tools/kitc-gen.sh list       list generations
#   tools/kitc-gen.sh prune [N]  delete all but the newest N generations (default 5) and failed candidates
#
# Layout (stage/ is not in git):
#   stage/gen-N/{kit,kit.kimg}              one generation: executable, image
#   stage/current -> gen-N                  the generation `next` compiles with
#   stage/failed-N/                         a candidate that failed verification (kept for inspection)
#
# `next` never touches the current generation. The candidate is promoted only if:
#   1. the current `kit` compiles std + the compiler/kit.toml project to an image that verifies (stage a),
#   2. a compiles them again (stage b), and b compiles them once more (stage c),
#   3. b.kimg == c.kimg byte for byte (fixed point),
#   4. b runs examples/fib.kit and examples/binary_trees.kit correctly,
#   5. the unit suite passes with b as the front end (kit_tests), unless QUICK=1.
# The promoted generation is b (the compiler built by the new sources' own output).
#
# Environment: KIT_BUILD (default build-rel); KIT_JOBS and KIT_NICE (tools/limits.sh).
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
KIT_BUILD=${KIT_BUILD:-build-rel}
KIT="$ROOT/$KIT_BUILD/kit"
KITRT="$ROOT/$KIT_BUILD/kitrt"
KIT_TESTS="$ROOT/$KIT_BUILD/kit_tests"
STAGE="$ROOT/stage"
unset KIT_KITC KIT_IMAGE
. tools/limits.sh

STD=(); RES=()
while IFS= read -r f; do
  if [[ $f == std/kit/* ]]; then STD+=(--std "$f"); fi
  RES+=(--resource "$f=$f")
done < <(find std -type f -name '*.kit' | LC_ALL=C sort)

for kind in app lib console; do
  RES+=(--resource-zip "templates/$kind.zip=templates/$kind")
done

say()  { printf '\033[1m==> %s\033[0m\n' "$*"; }
die()  { printf '\033[31merror:\033[0m %s\n' "$*" >&2; exit 1; }

gens() { ls -d "$STAGE"/gen-* 2>/dev/null | sed 's/.*gen-//' | sort -n; }
current_gen() { [ -L "$STAGE/current" ] && readlink "$STAGE/current" | sed 's/gen-//'; }
set_current() { ln -sfn "gen-$1" "$STAGE/current"; }

ensure_kit() {
  [ -d "$KIT_BUILD" ] || cmake -S . -B "$KIT_BUILD" -DCMAKE_BUILD_TYPE=Release >/dev/null
  cmake --build "$KIT_BUILD" -j"$JOBS" --target kitrt kit_exe kit_tests >/dev/null
}

# step LABEL CMD...: run CMD, log its output, report failure with the log.
step() {
  local label=$1; shift
  local log="$WORK/log.txt"
  local t0=$(date +%s.%N)
  local expected
  expected=$(python3 "$ROOT/tools/iterate.py" expected --kind bootstrap --name "$label" 2>/dev/null || true)
  local hint=""
  [ -n "$expected" ] && hint=", expected $expected"
  printf '    %-44s' "$label"
  if "$@" >>"$log" 2>&1; then
    local t1=$(date +%s.%N)
    local ms
    ms=$(awk -v a="$t0" -v b="$t1" 'BEGIN { printf "%d", (b - a) * 1000 }')
    python3 "$ROOT/tools/iterate.py" record --kind bootstrap --name "$label" --duration-ms "$ms" >/dev/null 2>&1 || true
    awk -v a="$t0" -v b="$t1" -v h="$hint" 'BEGIN { printf "ok  (%.2fs%s)\n", b - a, h }'
  else
    local t1=$(date +%s.%N)
    local ms
    ms=$(awk -v a="$t0" -v b="$t1" 'BEGIN { printf "%d", (b - a) * 1000 }')
    python3 "$ROOT/tools/iterate.py" record --kind bootstrap --name "$label" --duration-ms "$ms" --status failed >/dev/null 2>&1 || true
    printf 'FAILED\n'
    tail -n 30 "$log" >&2
    return 1
  fi
}

# compile_with KIT_EXE OUT.kimg: KIT_EXE compiles std and the compiler project
# -> OUT.kimg + OUT.kimg.std.kimg
compile_with() {
  local dir="$2.parts" parts
  rm -rf "$dir" && mkdir -p "$dir" &&
    "$1" compile "${STD[@]}" --emit-module std --emit-kimg "$2.std.kimg" --part &&
    "$1" compile "${STD[@]}" --project compiler --out-dir "$dir" &&
    mapfile -t parts < <(awk -F'\t' -v d="$dir" '$1 == "part-kimg" { print d "/" $2 }' "$dir/plan.txt") &&
    "$1" compile --link "$2.std.kimg" "${parts[@]}" -o "$2" &&
    rm -rf "$dir" &&
    "$1" compile --verify "$2"
}

package_kit() {  # package_kit KIMG STD_KIMG OUT_EXE
  "$KITRT" --image "$1" -- compile --package --runtime "$KITRT" --kimg "$1" \
    "${RES[@]}" --resource "std.kimg=$2" --precompile -o "$3"
}

run_expect() {  # run_expect EXE EXPECTED_FILE ARGS...
  local exe=$1 expected=$2; shift 2
  diff <("$exe" run "$@") "$expected"
}

cmd_seed() {
  ensure_kit
  mkdir -p "$STAGE"
  local n=0
  if [ -n "$(gens)" ]; then n=$(( $(gens | tail -1) + 1 )); fi
  WORK="$STAGE/gen-$n"; rm -rf "$WORK"; mkdir -p "$WORK"; : >"$WORK/log.txt"
  say "seeding generation $n from bootstrap/kit.kimg"
  cp bootstrap/kit.kimg "$WORK/kit.kimg"
  step "compile std.kimg from bootstrap/kit.kimg" \
    "$KITRT" --image "$WORK/kit.kimg" -- compile "${STD[@]}" --emit-module std --emit-kimg "$WORK/std.kimg" --part
  step "package kit from bootstrap/kit.kimg" \
    package_kit "$WORK/kit.kimg" "$WORK/std.kimg" "$WORK/kit"
  rm -f "$WORK/std.kimg"
  set_current "$n"
  say "current: gen-$n ($WORK/kit)"
}

verify_candidate() {  # verify_candidate CUR: stages a, b, c and checks, in $WORK
  local cur=$1 old="$STAGE/gen-$1/kit"
  step "a: gen-$cur compiles kit"                  compile_with "$old" "$WORK/a.kimg" || return 1
  step "   package a"                            package_kit "$WORK/a.kimg" "$WORK/a.kimg.std.kimg" "$WORK/a" || return 1
  step "b: a compiles kit"                       compile_with "$WORK/a" "$WORK/b.kimg" || return 1
  step "   package b"                            package_kit "$WORK/b.kimg" "$WORK/b.kimg.std.kimg" "$WORK/b" || return 1
  step "c: b compiles kit"                       compile_with "$WORK/b" "$WORK/c.kimg" || return 1
  step "fixed point: b.kimg == c.kimg"           cmp "$WORK/b.kimg" "$WORK/c.kimg" || return 1
  step "b runs examples/fib.kit 20 == 6765"        run_expect "$WORK/b" <(echo 6765) examples/fib.kit 20 || return 1
  step "b runs examples/binary_trees.kit 6"        run_expect "$WORK/b" tests/expected/binary_trees_6.out examples/binary_trees.kit 6 || return 1
  if [ "${QUICK:-0}" != 1 ]; then
    step "unit suite with b as the front end"    env KIT_KITC="$WORK/b.kimg" "$KIT_TESTS" || return 1
  fi
}

cmd_next() {
  ensure_kit
  [ -n "$(current_gen)" ] || cmd_seed
  local cur; cur=$(current_gen)
  local old="$STAGE/gen-$cur/kit"
  [ -x "$old" ] || die "current generation gen-$cur has no kit executable"
  local n=$(( $(gens | tail -1) + 1 ))
  WORK="$STAGE/candidate"; rm -rf "$WORK"; mkdir -p "$WORK"; : >"$WORK/log.txt"
  say "building gen-$n from the compiler/ project with gen-$cur"

  if ! verify_candidate "$cur"; then
    rm -rf "$STAGE/failed-$n"; mv "$WORK" "$STAGE/failed-$n"
    die "gen-$n failed verification; gen-$cur stays current. Files and log.txt: $STAGE/failed-$n"
  fi

  local dst="$STAGE/gen-$n"
  mkdir -p "$dst"
  mv "$WORK/b" "$dst/kit"; mv "$WORK/b.kimg" "$dst/kit.kimg"; mv "$WORK/log.txt" "$dst/log.txt"
  git rev-parse --short HEAD >"$dst/source-commit" 2>/dev/null || true
  git diff --quiet -- compiler driver std 2>/dev/null || echo "(uncommitted changes in compiler/, driver/ or std/)" >>"$dst/source-commit"
  rm -rf "$WORK"
  set_current "$n"
  # Keep the verified compiler binaries locally keyed by source/config, so
  # checking out an old commit can restore them without recompiling.
  python3 "$ROOT/tools/iterate.py" archive-compiler --build-dir "$KIT_BUILD" \
    --meta '{"verified_by":"kitc-gen next"}' >/dev/null 2>&1 || true
  say "promoted gen-$n (previous: gen-$cur, kept). Current: $dst/kit"
}

cmd_promote() {
  ensure_kit
  local cur; cur=$(current_gen); [ -n "$cur" ] || die "no current generation"
  local kimg="$STAGE/gen-$cur/kit.kimg"
  [ -f "$kimg" ] || die "gen-$cur has no kit.kimg"
  "$KIT" compile --verify "$kimg" >/dev/null || die "gen-$cur kit.kimg failed verification"
  cp "$kimg" "$ROOT/bootstrap/kit.kimg"
  say "promoted gen-$cur to bootstrap/kit.kimg"
}

cmd_rollback() {
  local cur; cur=$(current_gen); [ -n "$cur" ] || die "no current generation"
  local prev; prev=$(gens | awk -v c="$cur" '$1 < c' | tail -1)
  [ -n "$prev" ] || die "gen-$cur is the oldest generation"
  set_current "$prev"
  say "current: gen-$prev (gen-$cur is kept; 'next' builds a new generation from gen-$prev)"
}

cmd_list() {
  local cur; cur=$(current_gen || true)
  [ -n "$(gens)" ] || { echo "no generations; run 'make kitc-seed' or 'make kitc-next'"; return; }
  for g in $(gens); do
    local mark="  "; [ "$g" = "$cur" ] && mark="* "
    local src=""; [ -f "$STAGE/gen-$g/source-commit" ] && src=$(tr '\n' ' ' <"$STAGE/gen-$g/source-commit")
    [ -z "$src" ] && [ ! -f "$STAGE/gen-$g/kit.kimg" ] && src="(seed)"
    printf '%sgen-%-4s %s\n' "$mark" "$g" "$src"
  done
  ls -d "$STAGE"/failed-* 2>/dev/null | sed 's|.*/|  |; s|$|  (failed candidate)|' || true
}

cmd_prune() {
  local keep=${1:-5} cur; cur=$(current_gen || true)
  for g in $(gens | head -n -"$keep"); do
    [ "$g" = "$cur" ] && continue
    rm -rf "$STAGE/gen-$g"; echo "removed gen-$g"
  done
  rm -rf "$STAGE"/failed-* "$STAGE/candidate"
}

case "${1:-}" in
  next) cmd_next ;;
  seed) cmd_seed ;;
  promote) cmd_promote ;;
  rollback) cmd_rollback ;;
  list) cmd_list ;;
  prune) shift; cmd_prune "$@" ;;
  *) sed -n '2,10p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
