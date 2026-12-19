# CMake tree handling shared by tools/build.sh, tools/check.sh and tools/kitc-gen.sh.
# Source after tools/lib/ui.sh (and tools/limits.sh for JOBS), from the repo root.
#
#   kit_tree NAME            sets TREE_DIR and TREE_CFG for release|debug|asan
#   kit_configure DIR LABEL LOG CFG...   configure DIR (picks Ninja when installed)
#   kit_build DIR LABEL LOG [CMAKE_BUILD_ARGS...]
# Both run through $KIT_RUN (default ui_run; check.sh sets `run` to record timings too).
#   kit_hint_accelerators    one note when ninja/ccache are missing (KIT_NO_HINTS=1 silences it)
#
# Rebuild avoidance, in order of effect:
#   ccache   content-keyed compiler cache (also across trees, branches, worktrees, git checkouts that
#            only touch mtimes); CMakeLists.txt enables it automatically when installed.
#   Ninja    no-op builds in well under a second (Unix Makefiles rescans every dependency, ~10 s here)
#            and restat-based pruning of steps whose outputs did not change.
#   mold     faster links on Linux (CMakeLists.txt enables it when installed).

kit_tree() {
  case $1 in
    release) TREE_DIR=${KIT_BUILD:-build/release}; TREE_CFG=(-DCMAKE_BUILD_TYPE=Release) ;;
    debug) TREE_DIR=${KIT_CHECK_BUILD:-build}; TREE_CFG=(-DCMAKE_BUILD_TYPE=Debug) ;;
    asan) TREE_DIR=${KIT_CHECK_ASAN:-build/asan}; TREE_CFG=(-DKIT_SANITIZE=ON -DKIT_WERROR=ON) ;;
    *) return 1 ;;
  esac
}

# True when DIR has no usable configuration: no cache, or a configure that failed halfway
# (the cache is written before the build files).
kit_needs_configure() {
  [ ! -f "$1/CMakeCache.txt" ] || { [ ! -f "$1/build.ninja" ] && [ ! -f "$1/Makefile" ]; }
}

kit_hint_accelerators() {
  [ -z "${KIT_NO_HINTS:-}" ] || return 0
  local missing=()
  command -v ninja >/dev/null 2>&1 || missing+=(ninja)
  command -v ccache >/dev/null 2>&1 || missing+=(ccache)
  if [ ${#missing[@]} -gt 0 ]; then
    ui_note "tip: install ${missing[*]} for faster, content-cached rebuilds (e.g. brew install ${missing[*]}); KIT_NO_HINTS=1 hides this"
  fi
}

kit_configure() {  # kit_configure DIR LABEL LOG CFG...
  local dir=$1 label=$2 log=$3; shift 3
  local gen=()
  if command -v ninja >/dev/null 2>&1; then gen=(-G Ninja); fi
  kit_hint_accelerators
  ${KIT_RUN:-ui_run} "$label" "$log" cmake -S . -B "$dir" ${gen[@]+"${gen[@]}"} "$@"
}

kit_build() {  # kit_build DIR LABEL LOG [ARGS...]
  local dir=$1 label=$2 log=$3; shift 3
  ${KIT_RUN:-ui_run} "$label" "$log" cmake --build "$dir" -j"$JOBS" "$@"
}
