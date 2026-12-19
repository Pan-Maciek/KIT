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
# (CMake, plus ccache/mold when installed). Output follows tools/lib/ui.sh; logs go to
# build/logs/<tree>-{configure,build}.log.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
. tools/limits.sh
. tools/lib/ui.sh
ui_init

tree=${1:-release}
[ $# -eq 0 ] || shift
case $tree in
  release) dir=${KIT_BUILD:-build/release}; cfg=(-DCMAKE_BUILD_TYPE=Release) ;;
  debug) dir=build; cfg=(-DCMAKE_BUILD_TYPE=Debug) ;;
  asan) dir=build/asan; cfg=(-DKIT_SANITIZE=ON -DKIT_WERROR=ON) ;;
  -h|--help) sed -n '2,/^set -/{/^set -/!p;}' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
  *) ui_die "unknown tree '$tree' (release, debug or asan)" ;;
esac

LOGS="$ROOT/build/logs"
mkdir -p "$LOGS"
ui_head "build: $tree ($dir)"
if [ ! -f "$dir/CMakeCache.txt" ]; then
  ui_run "configure" "$LOGS/$tree-configure.log" cmake -S . -B "$dir" ${cfg[@]+"${cfg[@]}"} || { ui_result FAILED "configure $tree"; exit 1; }
fi
ui_run "build" "$LOGS/$tree-build.log" cmake --build "$dir" -j"$JOBS" "$@" || { ui_result FAILED "build $tree"; exit 1; }
ui_result ok "$tree built in $dir"
