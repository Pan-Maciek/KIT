#!/usr/bin/env bash
# Generations of the self-hosted `kit` executable as self-contained binaries.
#
#   tools/kitc-gen.sh next [--force]  build the next generation with the current one, verify it, promote it
#   tools/kitc-gen.sh seed            (re)create generation 0 from bootstrap/kit.kimg
#   tools/kitc-gen.sh promote         copy the current generation's image to bootstrap/kit.kimg
#   tools/kitc-gen.sh rollback        make the previous generation current again
#   tools/kitc-gen.sh list            list generations
#   tools/kitc-gen.sh prune [N]       delete all but the newest N generations (default 5) and failed candidates
#
# Layout (everything lives under build/, which is not in git):
#   build/stage/gen-N/{kit,kit.kimg,logs/}  one generation: executable, image, per-step logs
#   build/stage/current -> gen-N            the generation `next` compiles with
#   build/stage/failed-N/                   a candidate that failed verification (kept for inspection, with logs/)
#   build/release/                          the Release CMake tree providing kitrt-jit and kit_tests
#   build/logs/kitc-gen-*.log               setup output (configure and build of the Release tree)
#
# When the current generation's image format version differs from bootstrap/kit.kimg (for
# example after a format bump), `next` reseeds the current generation from the checked-in seed
# before building. Run `seed` explicitly to force a reseed at any other time.
#
# `next` never touches the current generation. The candidate is promoted only if:
#   1. the current `kit` compiles std + the compiler/kit.toml project to an image that verifies (stage a),
#   2. a compiles them again (stage b), and b compiles them once more (stage c),
#   3. b.kimg == c.kimg byte for byte (fixed point),
#   4. b runs examples/fib.kit and examples/binary_trees.kit correctly,
#   5. the unit suite passes with b as the front end (kit_tests), unless QUICK=1.
# The promoted generation is b (the compiler built by the new sources' own output).
#
# Caching: each generation records a hash of the compiler/runtime sources it was built from. `next`
# is a no-op while the current generation matches the sources (and was fully verified, or QUICK=1);
# --force (or KIT_ITERATE_NO_CACHE=1) rebuilds anyway.
#
# Environment: KIT_BUILD (default build/release); KIT_JOBS and KIT_NICE (tools/limits.sh);
# KIT_UI=plain|tty forces the output mode (tools/lib/ui.sh).
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
KIT_BUILD=${KIT_BUILD:-build/release}
KIT="$ROOT/$KIT_BUILD/kit"
KITRT="$ROOT/$KIT_BUILD/kitrt-jit"  # the runtime with the Kit JIT, which kit carries
KIT_TESTS="$ROOT/$KIT_BUILD/kit_tests"
STAGE="$ROOT/build/stage"
LOGS="$ROOT/build/logs"
unset KIT_KITC KIT_IMAGE
. tools/limits.sh
. tools/lib/ui.sh
. tools/lib/trees.sh
UI_LABEL_WIDTH=46
ui_init
mkdir -p "$ROOT/build" "$LOGS"

# One-time move of the old top-level stage/ directory (generations are self-contained binaries).
if [ -d "$ROOT/stage" ] && [ ! -e "$STAGE" ]; then
  mv "$ROOT/stage" "$STAGE"
  ui_note "moved stage/ to build/stage/"
fi

STD=(); RES=()
while IFS= read -r f; do
  if [[ $f == std/kit/* ]]; then STD+=(--std "$f"); fi
  RES+=(--resource "$f=$f")
done < <(find std -type f -name '*.kit' | LC_ALL=C sort)

for kind in app lib console; do
  RES+=(--resource-zip "templates/$kind.zip=templates/$kind")
done

die() { ui_result FAILED "$*"; exit 1; }

declare -A EXPECTED_MS=()
while IFS=$'\t' read -r n ms; do
  [ -n "$n" ] && EXPECTED_MS["$n"]=$ms
done < <(python3 "$ROOT/tools/iterate.py" expected-map --kind bootstrap 2>/dev/null || true)

gens() { ls -d "$STAGE"/gen-* 2>/dev/null | sed 's/.*gen-//' | sort -n; }
current_gen() { [ -L "$STAGE/current" ] && readlink "$STAGE/current" | sed 's/gen-//'; }
set_current() { ln -sfn "gen-$1" "$STAGE/current"; }

# Hash of everything that determines the compiler and runtime binaries (tools/iterate).
sources_hash() {
  python3 -c 'import sys; sys.path.insert(0, "tools"); import iterate; print(iterate.compiler_sources_hash())'
}

ensure_kit() {
  if kit_needs_configure "$KIT_BUILD"; then
    kit_configure "$KIT_BUILD" "configure $KIT_BUILD" "$LOGS/kitc-gen-configure.log" \
      -DCMAKE_BUILD_TYPE=Release || die "configure failed"
  fi
  kit_build "$KIT_BUILD" "build kitrt, kit, kit_tests ($KIT_BUILD)" "$LOGS/kitc-gen-build.log" \
    --target kitrt kit_exe kit_tests || die "build failed"
}

# step LABEL CMD...: run CMD with its output in a per-step log under $WORK/logs/.
STEP_N=0
step() {
  local label=$1; shift
  STEP_N=$(( STEP_N + 1 ))
  local slug=${label//[^a-zA-Z0-9]/-}
  UI_EXPECT_MS=${EXPECTED_MS["$label"]:-}
  if ui_run "$label" "$WORK/logs/$(printf '%02d' "$STEP_N")-${slug:0:40}.log" "$@"; then
    python3 "$ROOT/tools/iterate.py" record --kind bootstrap --name "$label" --duration-ms "$UI_LAST_MS" >/dev/null 2>&1 || true
  else
    python3 "$ROOT/tools/iterate.py" record --kind bootstrap --name "$label" --duration-ms "$UI_LAST_MS" --status failed >/dev/null 2>&1 || true
    return 1
  fi
}

# compile_with KIT_EXE OUT.kimg: KIT_EXE compiles std and the compiler project
# -> OUT.kimg + OUT.kimg.std.kimg
# `--link` already runs verifyAndSummarize on OUT.kimg, so skip a duplicate `--verify` here;
# `cmd_promote` still verifies independently before updating bootstrap/kit.kimg.
compile_with() {
  local dir="$2.parts" parts
  rm -rf "$dir" && mkdir -p "$dir" &&
    "$1" compile "${STD[@]}" --emit-module std --emit-kimg "$2.std.kimg" --part &&
    "$1" compile "${STD[@]}" --project compiler --out-dir "$dir" &&
    mapfile -t parts < <(awk -F'\t' -v d="$dir" '$1 == "part-kimg" { print d "/" $2 }' "$dir/plan.txt") &&
    "$1" compile --link "$2.std.kimg" "${parts[@]}" -o "$2" &&
    rm -rf "$dir"
}

package_kit() {  # package_kit KIMG STD_KIMG OUT_EXE
  "$KITRT" --image "$1" -- compile --package --runtime "$KITRT" --kimg "$1" \
    "${RES[@]}" --resource "std.kimg=$2" --precompile -o "$3"
}

# image_format_version FILE: print the header version of a .kimg, or fail if it is unreadable.
image_format_version() {
  python3 -c '
import struct, sys
with open(sys.argv[1], "rb") as f:
    head = f.read(12)
if len(head) != 12 or head[:4] != b"KITI":
    sys.exit(1)
print(struct.unpack("<I", head[8:12])[0])
' "$1"
}

run_expect() {  # run_expect EXE EXPECTED_FILE ARGS...
  local exe=$1 expected=$2; shift 2
  diff <("$exe" run "$@") "$expected"
}

new_work() {  # new_work DIR
  WORK=$1; rm -rf "$WORK"; mkdir -p "$WORK/logs"; STEP_N=0
}

cmd_seed() {
  ensure_kit
  mkdir -p "$STAGE"
  local n=0
  if [ -n "$(gens)" ]; then n=$(( $(gens | tail -1) + 1 )); fi
  new_work "$STAGE/gen-$n"
  ui_head "seeding generation $n from bootstrap/kit.kimg"
  cp bootstrap/kit.kimg "$WORK/kit.kimg"
  step "compile std.kimg from bootstrap/kit.kimg" \
    "$KITRT" --image "$WORK/kit.kimg" -- compile "${STD[@]}" --emit-module std --emit-kimg "$WORK/std.kimg" --part || die "seed failed (logs: $WORK/logs)"
  step "package kit from bootstrap/kit.kimg" \
    package_kit "$WORK/kit.kimg" "$WORK/std.kimg" "$WORK/kit" || die "seed failed (logs: $WORK/logs)"
  rm -f "$WORK/std.kimg"
  set_current "$n"
  ui_result ok "current: gen-$n ($WORK/kit)"
}

verify_candidate() {  # verify_candidate CUR: stages a, b, c and checks, in $WORK
  local cur=$1 old="$STAGE/gen-$1/kit"
  step "a: gen-$cur compiles kit"                  compile_with "$old" "$WORK/a.kimg" || return 1
  step "package a"                                 package_kit "$WORK/a.kimg" "$WORK/a.kimg.std.kimg" "$WORK/a" || return 1
  step "b: a compiles kit"                         compile_with "$WORK/a" "$WORK/b.kimg" || return 1
  step "package b"                                 package_kit "$WORK/b.kimg" "$WORK/b.kimg.std.kimg" "$WORK/b" || return 1
  step "c: b compiles kit"                         compile_with "$WORK/b" "$WORK/c.kimg" || return 1
  step "fixed point: b.kimg == c.kimg"             cmp "$WORK/b.kimg" "$WORK/c.kimg" || return 1
  step "b runs examples/fib.kit 20 == 6765"        run_expect "$WORK/b" <(echo 6765) examples/fib.kit 20 || return 1
  step "b runs examples/binary_trees.kit 6"        run_expect "$WORK/b" tests/expected/binary_trees_6.out examples/binary_trees.kit 6 || return 1
  if [ "${QUICK:-0}" != 1 ]; then
    step "unit suite with b as the front end"      env KIT_KITC="$WORK/b.kimg" "$KIT_TESTS" || return 1
  fi
}

cmd_next() {
  local force=0
  [ "${1:-}" = "--force" ] && force=1
  [ -z "${KIT_ITERATE_NO_CACHE:-}" ] || force=1
  [ -n "$(current_gen || true)" ] || { ensure_kit; cmd_seed; }
  local cur; cur=$(current_gen)
  local old="$STAGE/gen-$cur/kit"
  [ -x "$old" ] || die "current generation gen-$cur has no kit executable"

  # A seed promoted after an image format bump cannot package images produced by an older
  # staged generation. Refresh the staged generation from the seed instead of failing in
  # packaging with a format-version mismatch.
  local boot_ver cur_ver
  boot_ver=$(image_format_version "$ROOT/bootstrap/kit.kimg" || true)
  cur_ver=$(image_format_version "$STAGE/gen-$cur/kit.kimg" || true)
  if [ -n "$boot_ver" ] && [ "$cur_ver" != "$boot_ver" ]; then
    ui_note "gen-$cur image version ${cur_ver:-unknown} differs from bootstrap image version $boot_ver; reseeding"
    cmd_seed
    cur=$(current_gen)
    old="$STAGE/gen-$cur/kit"
  fi

  # Cache: the current generation was built from these exact sources and verified as far as asked.
  local hash; hash=$(sources_hash)
  if [ "$force" = 0 ] && [ -f "$STAGE/gen-$cur/inputs" ]; then
    local rec_hash rec_level
    read -r rec_hash rec_level <"$STAGE/gen-$cur/inputs" || true
    if [ "$rec_hash" = "$hash" ] && { [ "$rec_level" = full ] || [ "${QUICK:-0}" = 1 ]; }; then
      ui_cached "gen-$cur" "already built from these sources ($rec_level); --force to rebuild"
      ui_result ok "current: gen-$cur ($old)"
      return 0
    fi
  fi

  ensure_kit
  local n=$(( $(gens | tail -1) + 1 ))
  new_work "$STAGE/candidate"
  ui_head "building gen-$n from the compiler/ project with gen-$cur"

  if ! verify_candidate "$cur"; then
    rm -rf "$STAGE/failed-$n"; mv "$WORK" "$STAGE/failed-$n"
    die "gen-$n failed verification; gen-$cur stays current (files and logs: $STAGE/failed-$n)"
  fi

  local dst="$STAGE/gen-$n"
  mkdir -p "$dst"
  mv "$WORK/b" "$dst/kit"; mv "$WORK/b.kimg" "$dst/kit.kimg"; mv "$WORK/logs" "$dst/logs"
  git rev-parse --short HEAD >"$dst/source-commit" 2>/dev/null || true
  git diff --quiet -- compiler std 2>/dev/null || echo "(uncommitted changes in compiler/ or std/)" >>"$dst/source-commit"
  local level=full; [ "${QUICK:-0}" = 1 ] && level=quick
  echo "$hash $level" >"$dst/inputs"
  rm -rf "$WORK"
  set_current "$n"
  # Keep the verified compiler binaries locally keyed by source/config, so
  # checking out an old commit can restore them without recompiling.
  python3 "$ROOT/tools/iterate.py" archive-compiler --build-dir "$KIT_BUILD" \
    --meta '{"verified_by":"kitc-gen next"}' >/dev/null 2>&1 || true
  ui_result ok "promoted gen-$n (previous gen-$cur kept); current: $dst/kit"
}

cmd_promote() {
  ensure_kit
  local cur; cur=$(current_gen || true); [ -n "$cur" ] || die "no current generation"
  local kimg="$STAGE/gen-$cur/kit.kimg"
  [ -f "$kimg" ] || die "gen-$cur has no kit.kimg"
  if cmp -s "$kimg" "$ROOT/bootstrap/kit.kimg"; then
    ui_cached "promote gen-$cur" "bootstrap/kit.kimg already identical"
    ui_result ok "nothing to do"
    return 0
  fi
  "$KIT" compile --verify "$kimg" >/dev/null || die "gen-$cur kit.kimg failed verification"
  cp "$kimg" "$ROOT/bootstrap/kit.kimg"
  ui_result ok "promoted gen-$cur to bootstrap/kit.kimg"
}

cmd_rollback() {
  local cur; cur=$(current_gen || true); [ -n "$cur" ] || die "no current generation"
  local prev; prev=$(gens | awk -v c="$cur" '$1 < c' | tail -1)
  [ -n "$prev" ] || die "gen-$cur is the oldest generation"
  set_current "$prev"
  ui_result ok "current: gen-$prev (gen-$cur is kept; 'next' builds a new generation from gen-$prev)"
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
  next) shift; cmd_next "$@" ;;
  seed) cmd_seed ;;
  promote) cmd_promote ;;
  rollback) cmd_rollback ;;
  list) cmd_list ;;
  prune) shift; cmd_prune "$@" ;;
  *) sed -n '2,/^set -/{/^set -/!p;}' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
