#!/usr/bin/env bash
# Configure (once) and build one of the CMake trees, all under build/.
#
#   tools/build.sh [release|debug|asan] [CMAKE_BUILD_ARGS...]
#
#   release  build/release   Release            (default; what `make` builds)
#   debug    build            Debug              (build/kit, build/kit_tests; tools/check.sh)
#   asan     build/asan       Debug + sanitizers (tools/check.sh)
#
# The configure step is skipped when the tree is already configured; the build is incremental
# (CMake, plus Ninja/ccache/mold when installed, see tools/lib/trees.sh). Output follows
# tools/lib/ui.sh; logs go to build/logs/<tree>-{configure,build}.log.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
. tools/limits.sh
. tools/lib/ui.sh
. tools/lib/trees.sh
ui_init

tree=${1:-release}
[ $# -eq 0 ] || shift
case $tree in
  -h|--help) sed -n '2,/^set -/{/^set -/!p;}' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
esac
kit_tree "$tree" || ui_die "unknown tree '$tree' (release, debug or asan)"

LOGS="$ROOT/build/logs"
mkdir -p "$LOGS"
ui_head "build: $tree ($TREE_DIR)"
if [ ! -f "$TREE_DIR/CMakeCache.txt" ]; then
  kit_configure "$TREE_DIR" configure "$LOGS/$tree-configure.log" "${TREE_CFG[@]}" || { ui_result FAILED "configure $tree"; exit 1; }
fi
kit_build "$TREE_DIR" build "$LOGS/$tree-build.log" "$@" || { ui_result FAILED "build $tree"; exit 1; }
ui_result ok "$tree built in $TREE_DIR"
