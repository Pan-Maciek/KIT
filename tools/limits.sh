# Sourced by the build and test scripts: keeps them from starving the machine.
#
# Lowers this shell's priority (children inherit it) and sets JOBS, the number of
# parallel compiles and tests: one per core, but no more than one per 1.5GB of
# available memory, since `nice` does nothing about running out of it.
# KIT_JOBS overrides JOBS, KIT_NICE the niceness.
renice -n "${KIT_NICE:-10}" -p $$ >/dev/null 2>&1 || true

JOBS=${KIT_JOBS:-}
if [ -z "$JOBS" ]; then
  JOBS=$(nproc 2>/dev/null || sysctl -n hw.ncpu)
  if [ -r /proc/meminfo ]; then
    fit=$(awk '/^MemAvailable:/ { print int($2 / 1572864) }' /proc/meminfo)
    if [ "$fit" -lt "$JOBS" ]; then JOBS=$((fit > 0 ? fit : 1)); fi
  fi
fi
