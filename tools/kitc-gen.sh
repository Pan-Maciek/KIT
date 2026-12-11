#!/usr/bin/env bash
# Generations of the self-hosted compiler (kitc) as self-contained executables.
#
#   tools/kitc-gen.sh next       build the next generation with the current one, verify it, promote it
#   tools/kitc-gen.sh seed       (re)create generation 0 from bootstrap/kitc.kir
#   tools/kitc-gen.sh promote    copy the current generation's IR to bootstrap/kitc.kir
#   tools/kitc-gen.sh rollback   make the previous generation current again
#   tools/kitc-gen.sh list       list generations
#   tools/kitc-gen.sh prune [N]  delete all but the newest N generations (default 5) and failed candidates
#
# Layout (stage/ is not in git):
#   stage/gen-N/{kitc,kitc.kimg,kitc.kir}   one generation: executable, image, IR
#   stage/current -> gen-N                  the generation `next` compiles with
#   stage/failed-N/                         a candidate that failed verification (kept for inspection)
#
# `next` never touches the current generation. The candidate is promoted only if:
#   1. the current kitc compiles compiler/*.k to IR that verifies (stage a),
#   2. a compiles compiler/*.k again (stage b), and b compiles it once more (stage c),
#   3. b.kir == c.kir byte for byte (fixed point),
#   4. b compiles and runs examples/fib.k and examples/binary_trees.k correctly,
#   5. the unit suite passes with b as the front end (kit_tests), unless QUICK=1.
# The promoted generation is b (the compiler built by the new sources' own output).
#
# Environment: KIT_BUILD (default build-rel), KIT_JIT (default 1).
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
KIT_BUILD=${KIT_BUILD:-build-rel}
KIT="$ROOT/$KIT_BUILD/kit"
KIT_TESTS="$ROOT/$KIT_BUILD/kit_tests"
STAGE="$ROOT/stage"
export KIT_JIT=${KIT_JIT:-1}
unset KIT_KITC

SRCS=(compiler/Diag.k compiler/Lexer.k compiler/Ast.k compiler/Parser.k compiler/Types.k
      compiler/SemaFlow.k compiler/SemaTables.k compiler/Sema.k compiler/SemaBody.k
      compiler/Ir.k compiler/Lower.k compiler/ProjectBuild.k compiler/Main.k
      driver/src/*.k)
STD=(); for f in std/*.k; do STD+=(--std "$f"); done

say()  { printf '\033[1m==> %s\033[0m\n' "$*"; }
die()  { printf '\033[31merror:\033[0m %s\n' "$*" >&2; exit 1; }

gens() { ls -d "$STAGE"/gen-* 2>/dev/null | sed 's/.*gen-//' | sort -n; }
current_gen() { [ -L "$STAGE/current" ] && readlink "$STAGE/current" | sed 's/gen-//'; }
set_current() { ln -sfn "gen-$1" "$STAGE/current"; }

ensure_kit() {
  [ -d "$KIT_BUILD" ] || cmake -S . -B "$KIT_BUILD" -DCMAKE_BUILD_TYPE=Release >/dev/null
  cmake --build "$KIT_BUILD" -j --target kit kit_tests >/dev/null
}

# step LABEL CMD...: run CMD, log its output, report failure with the log.
step() {
  local label=$1; shift
  local log="$WORK/log.txt"
  printf '    %-44s' "$label"
  local t0=$(date +%s.%N)
  if "$@" >>"$log" 2>&1; then
    awk -v a="$t0" -v b="$(date +%s.%N)" 'BEGIN { printf "ok  (%.2fs)\n", b - a }'
  else
    printf 'FAILED\n'
    tail -n 30 "$log" >&2
    return 1
  fi
}

compile_with() {  # compile_with KITC OUT.kir: KITC compiles the compiler to OUT.kir, verified
  # Like cmake/build_kitc.cmake: std and the compiler as module parts, linked
  # (OUT.kir is the linked IR).
  "$1" "${STD[@]}" --emit-module std -o "$2.std.kir" &&
    "$1" "${STD[@]}" --external std "${SRCS[@]}" -o "$2.part.kir" &&
    "$KIT" fmt "$2.std.kir" "$2.part.kir" >"$2" && "$KIT" check "$2"
}

run_expect() {  # run_expect KIR EXPECTED_FILE ARGS...
  local kir=$1 expected=$2; shift 2
  diff <("$KIT" run "$kir" "$@") "$expected"
}

cmd_seed() {
  ensure_kit
  mkdir -p "$STAGE"
  local n=0
  if [ -n "$(gens)" ]; then n=$(( $(gens | tail -1) + 1 )); fi
  WORK="$STAGE/gen-$n"; rm -rf "$WORK"; mkdir -p "$WORK"; : >"$WORK/log.txt"
  say "seeding generation $n from bootstrap/kitc.kir"
  step "kit build bootstrap/kitc.kir" "$KIT" build bootstrap/kitc.kir -o "$WORK/kitc"
  step "same, as an image"            "$KIT" build --image-only bootstrap/kitc.kir -o "$WORK/kitc.kimg"
  cp bootstrap/kitc.kir "$WORK/kitc.kir"
  set_current "$n"
  say "current: gen-$n ($WORK/kitc)"
}

verify_candidate() {  # verify_candidate CUR: stages a, b, c and checks, in $WORK
  local cur=$1 old="$STAGE/gen-$1/kitc"
  step "a: gen-$cur compiles the compiler"       compile_with "$old" "$WORK/a.kir" || return 1
  step "   build a"                              "$KIT" build "$WORK/a.kir" -o "$WORK/a" || return 1
  step "b: a compiles the compiler"              compile_with "$WORK/a" "$WORK/b.kir" || return 1
  step "   build b"                              "$KIT" build "$WORK/b.kir" -o "$WORK/b" || return 1
  step "c: b compiles the compiler"              compile_with "$WORK/b" "$WORK/c.kir" || return 1
  step "fixed point: b.kir == c.kir"             cmp "$WORK/b.kir" "$WORK/c.kir" || return 1
  step "b compiles examples/fib.k"               "$WORK/b" "${STD[@]}" examples/fib.k -o "$WORK/fib.kir" || return 1
  step "   fib 20 == 6765"                       run_expect "$WORK/fib.kir" <(echo 6765) 20 || return 1
  step "b compiles examples/binary_trees.k"      "$WORK/b" "${STD[@]}" examples/binary_trees.k -o "$WORK/bt.kir" || return 1
  step "   binary_trees 6 output"                run_expect "$WORK/bt.kir" tests/expected/binary_trees_6.out 6 || return 1
  if [ "${QUICK:-0}" != 1 ]; then
    step "   image of b"                         "$KIT" build --image-only "$WORK/b.kir" -o "$WORK/b.kimg" || return 1
    step "unit suite with b as the front end"    env KIT_KITC="$WORK/b.kimg" "$KIT_TESTS" || return 1
  fi
}

cmd_next() {
  ensure_kit
  [ -n "$(current_gen)" ] || cmd_seed
  local cur; cur=$(current_gen)
  local old="$STAGE/gen-$cur/kitc"
  [ -x "$old" ] || die "current generation gen-$cur has no kitc executable"
  local n=$(( $(gens | tail -1) + 1 ))
  WORK="$STAGE/candidate"; rm -rf "$WORK"; mkdir -p "$WORK"; : >"$WORK/log.txt"
  say "building gen-$n from compiler/*.k with gen-$cur (KIT_JIT=$KIT_JIT)"

  if ! verify_candidate "$cur"; then
    rm -rf "$STAGE/failed-$n"; mv "$WORK" "$STAGE/failed-$n"
    die "gen-$n failed verification; gen-$cur stays current. Files and log.txt: $STAGE/failed-$n"
  fi

  local dst="$STAGE/gen-$n"
  mkdir -p "$dst"
  mv "$WORK/b" "$dst/kitc"; mv "$WORK/b.kir" "$dst/kitc.kir"; mv "$WORK/log.txt" "$dst/log.txt"
  if [ -f "$WORK/b.kimg" ]; then mv "$WORK/b.kimg" "$dst/kitc.kimg"; else "$KIT" build --image-only "$dst/kitc.kir" -o "$dst/kitc.kimg"; fi
  git rev-parse --short HEAD >"$dst/source-commit" 2>/dev/null || true
  git diff --quiet -- compiler driver std 2>/dev/null || echo "(uncommitted changes in compiler/, driver/ or std/)" >>"$dst/source-commit"
  rm -rf "$WORK"
  set_current "$n"
  say "promoted gen-$n (previous: gen-$cur, kept). Current: $dst/kitc"
}

cmd_promote() {
  ensure_kit
  local cur; cur=$(current_gen); [ -n "$cur" ] || die "no current generation"
  local kir="$STAGE/gen-$cur/kitc.kir"
  [ -f "$kir" ] || die "gen-$cur has no kitc.kir"
  "$KIT" check "$kir" >/dev/null || die "gen-$cur kitc.kir failed verification"
  cp "$kir" "$ROOT/bootstrap/kitc.kir"
  say "promoted gen-$cur to bootstrap/kitc.kir"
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
    [ -z "$src" ] && [ ! -f "$STAGE/gen-$g/kitc.kir" ] && src="(seed)"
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
