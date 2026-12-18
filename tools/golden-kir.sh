#!/usr/bin/env bash
# Compares the lowered IR (`kit compile --emit-kir`) that two kit binaries produce for the same programs.
# Use it for lowering refactors that must not change the emitted IR:
#
#   tools/golden-kir.sh OLD_KIT NEW_KIT [FILE.kit ...]
#
# With no files it uses examples/*.kit and tests/data/golden/*.kit. Prints one line per
# program (same / DIFF / ERR) and exits non-zero if any program differs or fails.
set -uo pipefail

cd "$(dirname "$0")/.."
[ $# -ge 2 ] || { echo "usage: $0 OLD_KIT NEW_KIT [FILE.kit ...]" >&2; exit 2; }
old=$1 new=$2
shift 2
files=("$@")
[ ${#files[@]} -gt 0 ] || files=(examples/*.kit tests/data/golden/*.kit)

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
status=0
for f in "${files[@]}"; do
  n=$(basename "$f" .kit)
  failed=0
  for v in old new; do
    bin=$([ $v = old ] && echo "$old" || echo "$new")
    # `ir FILE` is the spelling of binaries from before `compile --emit-kir` used the bundled std.
    if ! "$bin" compile --emit-kir "$f" > "$work/$n-$v.kir" 2>/dev/null &&
       ! "$bin" ir "$f" > "$work/$n-$v.kir" 2>/dev/null; then
      failed=1
    fi
  done
  if [ $failed -eq 1 ]; then
    echo "ERR   $f"
    status=1
  elif cmp -s "$work/$n-old.kir" "$work/$n-new.kir"; then
    echo "same  $f"
  else
    echo "DIFF  $f"
    status=1
  fi
done
exit $status
