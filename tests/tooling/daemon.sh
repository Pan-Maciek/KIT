#!/usr/bin/env bash
# The compiler daemon (compiler/daemon/): with KIT_DAEMON=1 every answer equals the direct one, no
# answer is stale, and any daemon failure falls back.
# Usage: daemon.sh KIT SOURCE_DIR answers|projects|changes|failures (independent parts, to run in parallel)
set -u
kit_bin=$1
source_dir=$2
part=$3
unset KIT_DAEMON KIT_DAEMON_DEBUG KIT_GC_STRESS KIT_LOG KIT_JIT_DUMP
# Short, since socket paths are.
work=$(mktemp -d /tmp/kit-daemon-test.XXXXXX) || exit 1
export XDG_RUNTIME_DIR="$work/run" KIT_DAEMON_LOG="$work/daemon.log" KIT_DAEMON_IDLE_MS=60000
mkdir -m 700 "$XDG_RUNTIME_DIR"
dir="$XDG_RUNTIME_DIR/kit-daemon"

cleanup() {
  # Only daemons of this test's runtime directory.
  for pid in $(pgrep -f "daemon serve $dir " 2>/dev/null); do kill -CONT "$pid"; kill -9 "$pid"; done 2>/dev/null
  rm -rf "$work"
}
trap cleanup EXIT

fail() {
  echo "FAIL: $*" >&2
  [ -f "$work/daemon.log" ] && tail -20 "$work/daemon.log" >&2
  exit 1
}

kit=$kit_bin
on() { KIT_DAEMON=1 timeout 120 "$kit" "$@"; }
off() { timeout 120 "$kit" "$@"; }
pids() { pgrep -f "daemon serve $dir " 2>/dev/null; }
running() { pids | wc -l; }
loads() { "$kit" daemon status --json | grep -o '"loads":[0-9]*' | cut -d: -f2; }

# Runs a command both ways and compares stdout, stderr and status. `answered` tells whether a daemon answered.
same() {
  off "$@" >"$work/o1" 2>"$work/e1"; s1=$?
  KIT_DAEMON_DEBUG=1 on "$@" >"$work/o2" 2>"$work/e3"; s2=$?
  answered=0
  grep -q "^kit daemon: answered by the daemon$" "$work/e3" && answered=1
  grep -v "^kit daemon: " "$work/e3" >"$work/e2"
  [ $s1 = $s2 ] || fail "status of '$*': direct $s1, daemon $s2: $(cat "$work/e3")"
  cmp -s "$work/o1" "$work/o2" || fail "stdout of '$*': $(diff "$work/o1" "$work/o2")"
  cmp -s "$work/e1" "$work/e2" || fail "stderr of '$*': $(diff "$work/e1" "$work/e2")"
}
# The same, and the daemon really answered.
served() {
  same "$@"
  [ $answered = 1 ] || fail "'$*' was not answered by the daemon: $(cat "$work/e3")"
}

make_project() {  # make_project DIR NAME
  mkdir -p "$1/src/sub" "$1/lib/src"
  cat >"$1/kit.toml" <<TOML
[module]
name = "$2"
[dependencies]
helper = { path = "lib" }
TOML
  printf '[module]\nname = "helper"\nkind = "library"\n' >"$1/lib/kit.toml"
  printf 'package helper\n\nfun twice(x: Int): Int = x + x\n' >"$1/lib/src/Helper.kit"
  cat >"$1/src/Main.kit" <<KIT
import helper.*
import kit.core.*
import kit.collection.*
import kit.io.*

trait Shape {
    fun area(): Int
}

class Square(val side: Int) : Shape {
    override fun area(): Int = side * side
}

// TODO: more shapes
fun ${2}Total(shapes: List<Shape>): Int {
    var sum = 0
    for (s in shapes) sum = sum + twice(s.area())
    return sum
}

fun main() {
    val list = ArrayList<Shape>()
    list.add(Square(2))
    println(${2}Total(list))
}
KIT
}

p="$work/app"
make_project "$p" demo
cd "$p" || exit 1

test_answers() {
# Without the variable nothing starts.
off query symbols >/dev/null || fail "direct query"
[ "$(running)" = 0 ] || fail "a daemon started without KIT_DAEMON=1"

# --- identical answers ---
for command in "query symbols" "query symbols --json" "query symbols Sq" "query def Square" \
  "query def demoTotal --json" "query refs Shape.area --include-decl" "query callers demoTotal" \
  "query impls Shape" "query type src/Main.kit:16:9" "query effects main --explain" "query diagnostics" \
  "query diagnostics --json" "query def nothing" "query def nothing --json" "query def src/Main.kit:999:1" \
  "todos" "todos --json" "check" "check --json" "check --with-tests" "refactor rename Square Box --diff" \
  "refactor rename Square Box --check --json" "refactor rename nothing other" "refactor organize-imports --diff" \
  "query symbols --path ."; do
  # shellcheck disable=SC2086
  served $command
done
# Usage errors never reach the daemon.
same query def
[ $answered = 0 ] || fail "a usage error reached the daemon"
# Forced colors, for errors and results alike.
export CLICOLOR_FORCE=1
served query def Square
served query def nothing
served refactor rename Square Box --diff
unset CLICOLOR_FORCE
[ "$(running)" = 1 ] || fail "expected one daemon, got $(running)"

# The snapshot is reused while nothing changes.
before=$(loads)
on query def Square >/dev/null && on query def Shape >/dev/null || fail "query"
[ "$(loads)" = "$before" ] || fail "unchanged sources were loaded again ($before, $(loads))"

# A pipe ends with the command: the daemon holds none of its ends.
on daemon stop >/dev/null || fail "stop"
[ "$(running)" = 0 ] || fail "stop left a daemon"
KIT_DAEMON=1 timeout 60 "$kit" query symbols 2>&1 | timeout 30 cat >/dev/null || fail "the pipe stayed open"

# --- relative paths and subdirectories ---
cd "$p/src" || exit 1
served query def Square
served query def Main.kit:11:7
served query symbols --path Main.kit
served todos
served query symbols --path ../lib
cd "$p" || exit 1
}

test_projects() {
# --- refactorings write exactly what a direct run writes, once ---
cp -r "$p" "$work/direct"
(cd "$work/direct" && off refactor rename Square Box) >"$work/o1" 2>"$work/e1"; s1=$?
on refactor rename Square Box >"$work/o2" 2>"$work/e2"; s2=$?
[ $s1 = 0 ] && [ $s2 = 0 ] || fail "rename: $s1 $s2 $(cat "$work/e2")"
cmp -s "$work/o1" "$work/o2" || fail "rename output: $(diff "$work/o1" "$work/o2")"
diff -r "$p" "$work/direct" >/dev/null || fail "rename wrote other files"
grep -q "class Box" src/Main.kit || fail "rename did not apply"
served query def Box

# --- two roots are never mixed ---
q="$work/other"
make_project "$q" second
served query def Box
cd "$q" || exit 1
served query def secondTotal
served query symbols
[ "$(running)" -ge 2 ] || fail "expected a daemon per root"
# A path into the other project goes to its daemon.
served query symbols --path "$p"
cd "$p" || exit 1
served query def secondTotal

# --- concurrent clients ---
for i in 1 2 3 4; do on query symbols >"$work/c$i" 2>&1 & done
wait
off query symbols >"$work/o1"
for i in 1 2 3 4; do cmp -s "$work/o1" "$work/c$i" || fail "concurrent client $i: $(head -5 "$work/c$i")"; done
# Two clients that start the daemon at once end up with one.
"$kit" daemon stop --all >/dev/null || fail "stop --all"
[ "$(running)" = 0 ] || fail "stop --all left a daemon"
on query symbols >"$work/c1" 2>&1 &
on query symbols >"$work/c2" 2>&1 &
wait
cmp -s "$work/o1" "$work/c1" && cmp -s "$work/o1" "$work/c2" || fail "clients racing to start"
sleep 0.5
[ "$(running)" = 1 ] || fail "racing clients left $(running) daemons"
}

test_changes() {
# --- changes are noticed ---
on query def demoTotal >/dev/null || fail "query"
sed -i 's/var sum = 0/var sum = 1/; s/fun demoTotal/fun demoSum/; s/println(demoTotal/println(demoSum/' src/Main.kit
served query def demoSum
served query def demoTotal
# An added file, then a changed and a deleted one.
printf 'fun addedLater(): Int = 1\n' >src/sub/Added.kit
served query def addedLater
served check
printf 'fun addedLater(): Int = "text"\n' >src/sub/Added.kit
served check
served check --json
served query diagnostics
rm src/sub/Added.kit
served query def addedLater
served check
# A dependency's source and manifest.
printf 'package helper\n\nfun twice(x: Int): Int = x * 2\n\nfun thrice(x: Int): Int = x * 3\n' >lib/src/Helper.kit
served query def helper.thrice
printf '[module]\nname = "renamed"\nkind = "library"\n' >lib/kit.toml
served check
served query symbols
printf '[module]\nname = "helper"\nkind = "library"\n' >lib/kit.toml
served check
cp kit.toml "$work/kit.toml.saved"
printf '[module]\nname = "demo"\n' >kit.toml
served check
served query diagnostics
printf 'not toml [\n' >kit.toml
same check
same query symbols
cp "$work/kit.toml.saved" kit.toml

# The std of a kit checkout is read from disk.
repo="$work/repo"
mkdir -p "$repo/compiler"
cp -r "$source_dir/std" "$repo/std"
: >"$repo/compiler/kit.toml"
make_project "$repo/app" inside
cd "$repo/app" || exit 1
served query def Square
served query def brandNewStdFunction
printf '\nfun brandNewStdFunction(): Int = 7\n' >>"$repo/std/kit/core/Math.kit"
served query def brandNewStdFunction
cd "$p" || exit 1
}

test_failures() {
# --- failures fall back ---
served query symbols
daemon=$(pids)
kill -STOP "$daemon"
KIT_DAEMON_BUSY_MS=500 KIT_DAEMON_DEBUG=1 on query symbols >"$work/o2" 2>"$work/e2" || fail "hung daemon: status"
cmp -s "$work/o1" "$work/o2" || fail "hung daemon: output"
grep -q "unresponsive" "$work/e2" || fail "hung daemon: $(cat "$work/e2")"
# Killed while a client waits for it.
KIT_DAEMON_DEBUG=1 on query symbols >"$work/o2" 2>"$work/e2" &
client=$!
sleep 1.5
kill -9 "$daemon"
wait $client || fail "killed daemon: status"
cmp -s "$work/o1" "$work/o2" || fail "killed daemon: output"
grep -q "answered by" "$work/e2" && fail "killed daemon answered"
# Its socket is stale; the next client starts another.
served query symbols

# A hung daemon never leaves a refactoring applied twice.
daemon=$(pids)
kill -STOP "$daemon"
KIT_DAEMON_BUSY_MS=500 on refactor rename Square Crate >/dev/null || fail "rename with a hung daemon"
kill -CONT "$daemon"
sleep 1
grep -q "class Crate" src/Main.kit || fail "fallback rename did not apply"
[ "$(grep -c Crate src/Main.kit)" = 2 ] || fail "rename applied twice"
served query def Crate

# stop kills a daemon that does not answer, and nothing else.
daemon=$(pids)
kill -STOP "$daemon"
"$kit" daemon stop >/dev/null || fail "stop of a hung daemon"
[ "$(running)" = 0 ] || fail "stop left a hung daemon"

# --- lifetime ---
KIT_DAEMON_IDLE_MS=700 on query symbols >/dev/null || fail "query"
[ "$(running)" = 1 ] || fail "no daemon for the idle test"
for i in $(seq 100); do [ "$(running)" = 0 ] && break; sleep 0.1; done
[ "$(running)" = 0 ] || fail "no exit when idle"
# The project root disappears.
q="$work/other"
make_project "$q" second
cp -r "$q" "$work/gone"
(cd "$work/gone" && on query symbols >/dev/null) || fail "query"
rm -rf "$work/gone"
for i in $(seq 100); do [ "$(running)" = 0 ] && break; sleep 0.1; done
[ "$(running)" = 0 ] || fail "no exit when the root disappeared"
# The binary is replaced or removed.
cp "$kit_bin" "$work/kit"
kit="$work/kit"
served query symbols
old=$(pids)
cp "$kit_bin" "$work/kit.new"
mv "$work/kit.new" "$work/kit"
for i in $(seq 100); do kill -0 "$old" 2>/dev/null || break; sleep 0.1; done
kill -0 "$old" 2>/dev/null && fail "the daemon of a replaced binary stayed"
served query symbols
# A removed binary.
old=$(pids)
rm "$work/kit"
for i in $(seq 100); do kill -0 "$old" 2>/dev/null || break; sleep 0.1; done
kill -0 "$old" 2>/dev/null && fail "the daemon of a removed binary stayed"
kit=$kit_bin

# --- the cap ---
KIT_DAEMON_MAX=1 on query symbols >/dev/null || fail "query"
cd "$q" || exit 1
KIT_DAEMON_MAX=1 KIT_DAEMON_DEBUG=1 on query def secondTotal >/dev/null 2>"$work/e2" || fail "query at the cap"
grep -q "no daemon started" "$work/e2" || fail "the cap was not kept: $(cat "$work/e2")"
[ "$(running)" = 1 ] || fail "over the cap: $(running)"
"$kit" daemon stop --all >/dev/null
# An idle daemon makes room.
cd "$p" || exit 1
KIT_DAEMON_MAX=1 KIT_DAEMON_EVICT_MS=200 on query symbols >/dev/null || fail "query"
sleep 0.5
cd "$q" || exit 1
KIT_DAEMON_MAX=1 KIT_DAEMON_DEBUG=1 on query def secondTotal >/dev/null 2>"$work/e2" || fail "query"
grep -q "answered by the daemon" "$work/e2" || fail "no eviction: $(cat "$work/e2")"
[ "$(running)" = 1 ] || fail "over the cap after eviction: $(running)"
"$kit" daemon stop --all >/dev/null
[ "$(running)" = 0 ] || fail "a daemon remains"
}

case $part in
  answers|projects|changes|failures) "test_$part" ;;
  *) fail "unknown part '$part'" ;;
esac
echo "daemon: ok"
