# Shared console UI for the build scripts (tools/check.sh, tools/kitc-gen.sh, make).
# Source it: `. "$ROOT/tools/lib/ui.sh"`; needs bash 4+.
#
# Two output modes, chosen once by ui_init:
#   interactive (stdout is a TTY, TERM != dumb): colours, a live spinner line with elapsed time
#     and the last line of the step's output, and a final tick/cross line per step.
#   plain (pipes, CI, agents): no escape codes and no rewriting. One line per finished step,
#     `ok|FAIL|cached|skip  label  detail`, a heartbeat line every 30 s of a long step, the error
#     excerpt on failure, and a final `result:` line that is easy to grep.
# NO_COLOR=1 drops the colours, KIT_UI=plain|tty forces a mode.
#
# Every step's full output goes to a log file (callers keep them under build/logs/).
#
#   ui_init
#   ui_head TEXT
#   ui_run LABEL LOGFILE CMD...      run CMD quietly; returns CMD's status (prints the failure excerpt)
#   ui_cached LABEL DETAIL           a step that was satisfied from a cache
#   ui_skip LABEL DETAIL             a step that was not needed
#   ui_note TEXT / ui_warn TEXT / ui_die TEXT
#   ui_result ok|FAILED TEXT         final summary line
#   ui_now_ms / ui_fmt_ms MS         time helpers
#   UI_FAIL_PATTERN                  ERE selecting the error lines to quote on failure

UI_FAIL_PATTERN=${UI_FAIL_PATTERN:-'CMake Error|error:|FAILED|^FAIL|\*\*\*(Failed|Exception)|runtime error|ERROR: .*Sanitizer|panic|Assertion'}
UI_LABEL_WIDTH=${UI_LABEL_WIDTH:-34}
UI_HEARTBEAT_S=${UI_HEARTBEAT_S:-30}

ui_init() {
  UI_TTY=0
  case ${KIT_UI:-auto} in
    tty) UI_TTY=1 ;;
    plain) UI_TTY=0 ;;
    *) if [ -t 1 ] && [ "${TERM:-dumb}" != dumb ] && [ -z "${CI:-}" ]; then UI_TTY=1; fi ;;
  esac
  UI_COLOR=0
  if [ "$UI_TTY" = 1 ] && [ -z "${NO_COLOR:-}" ]; then UI_COLOR=1; fi
  if [ "$UI_COLOR" = 1 ]; then
    C_B=$'\033[1m' C_D=$'\033[2m' C_R=$'\033[31m' C_G=$'\033[32m' C_Y=$'\033[33m' C_C=$'\033[36m' C_X=$'\033[0m'
  else
    C_B='' C_D='' C_R='' C_G='' C_Y='' C_C='' C_X=''
  fi
  UI_COLS=${COLUMNS:-}
  if [ -z "$UI_COLS" ] && [ "$UI_TTY" = 1 ]; then UI_COLS=$(tput cols 2>/dev/null || echo 80); fi
  UI_COLS=${UI_COLS:-100}
  UI_T0=$(ui_now_ms)
}

ui_now_ms() {
  if [ -n "${EPOCHREALTIME:-}" ]; then
    local s=${EPOCHREALTIME%.*} us=${EPOCHREALTIME#*.}
    us=${us}000000
    echo $(( 10#$s * 1000 + 10#${us:0:3} ))
  else
    python3 -c 'import time; print(int(time.time() * 1000))'
  fi
}

ui_fmt_ms() {
  local d=$(( $1 < 0 ? 0 : $1 ))
  if [ "$d" -ge 60000 ]; then
    printf '%dm%02ds' $(( d / 60000 )) $(( d % 60000 / 1000 ))
  else
    local tenths=$(( (d + 50) / 100 ))
    printf '%d.%ds' $(( tenths / 10 )) $(( tenths % 10 ))
  fi
}

ui_head() {
  if [ "$UI_TTY" = 1 ]; then printf '%s==> %s%s\n' "$C_B" "$*" "$C_X"; else printf '==> %s\n' "$*"; fi
}
ui_note() { printf '    %s%s%s\n' "$C_D" "$*" "$C_X"; }
ui_warn() { printf '%swarning:%s %s\n' "$C_Y" "$C_X" "$*" >&2; }
ui_die() { printf '%serror:%s %s\n' "$C_R" "$C_X" "$*" >&2; exit 1; }

# One finished-step line. $1 status word, $2 colour, $3 symbol (tty only), $4 label, $5 detail.
_ui_line() {
  local status=$1 colour=$2 sym=$3 label=$4 detail=${5:-}
  if [ "$UI_TTY" = 1 ]; then
    printf '\r\033[K  %s%s%s %-*s %s%s%s\n' "$colour" "$sym" "$C_X" "$UI_LABEL_WIDTH" "$label" "$C_D" "$detail" "$C_X"
  else
    printf '%-6s %-*s %s\n' "$status" "$UI_LABEL_WIDTH" "$label" "$detail"
  fi
}

ui_cached() { _ui_line cached "$C_C" '↺' "$1" "${2:-}"; }
ui_skip()   { _ui_line skip "$C_D" '–' "$1" "${2:-}"; }

# Strip ANSI colour/control sequences and CR from a display line. Build tools
# (CMake makefiles) keep colours in redirected logs, so terminal display must
# remove the whole CSI sequence, not just its ESC byte.
_ui_strip_ansi() {
  local esc=$'\033'
  sed -e "s/${esc}\[[0-9;?]*[A-Za-z]//g" -e 's/\r//g'
}

# The most useful lines of a failed step's log: the error lines with context, else the tail.
_ui_excerpt() {
  local log=$1
  if grep -a -E -q -e "$UI_FAIL_PATTERN" "$log" 2>/dev/null; then
    grep -a -E -A6 -e "$UI_FAIL_PATTERN" "$log" | head -n 40 | _ui_strip_ansi
  else
    tail -n 30 "$log" | _ui_strip_ansi
  fi
  sed -n '/tests passed,/,$p' "$log" 2>/dev/null | head -n 40 | _ui_strip_ansi
}

# ui_run LABEL LOG CMD...  [UI_EXPECT_MS=N for an "expected" hint; UI_LAST_MS receives the duration]
ui_run() {
  local label=$1 log=$2; shift 2
  local t0 pid rc=0 frames=(⠋ ⠙ ⠹ ⠸ ⠼ ⠴ ⠦ ⠧ ⠇ ⠏) i=0 last='' beat=$UI_HEARTBEAT_S
  mkdir -p "$(dirname "$log")"
  t0=$(ui_now_ms)
  "$@" >"$log" 2>&1 </dev/null &
  pid=$!
  trap 'kill "$pid" 2>/dev/null; printf "\n"; exit 130' INT TERM
  while kill -0 "$pid" 2>/dev/null; do
    local el=$(( $(ui_now_ms) - t0 ))
    if [ "$UI_TTY" = 1 ]; then
      if [ $(( i % 4 )) = 0 ]; then
        last=$(tail -n 1 "$log" 2>/dev/null | _ui_strip_ansi | tr -c '[:print:]' ' ')
        last=${last:0:$(( UI_COLS - UI_LABEL_WIDTH - 20 > 10 ? UI_COLS - UI_LABEL_WIDTH - 20 : 10 ))}
      fi
      printf '\r\033[K  %s%s%s %-*s %s%s  %s%s' "$C_C" "${frames[i % 10]}" "$C_X" "$UI_LABEL_WIDTH" "$label" \
        "$C_D" "$(ui_fmt_ms "$el")" "$last" "$C_X"
    elif [ "$el" -ge $(( beat * 1000 )) ]; then
      printf '...    %-*s still running (%s)\n' "$UI_LABEL_WIDTH" "$label" "$(ui_fmt_ms "$el")"
      beat=$(( beat + UI_HEARTBEAT_S ))
    fi
    i=$(( i + 1 ))
    sleep 0.1
  done
  wait "$pid" || rc=$?
  trap - INT TERM
  UI_LAST_MS=$(( $(ui_now_ms) - t0 ))
  local detail; detail=$(ui_fmt_ms "$UI_LAST_MS")
  if [ -n "${UI_EXPECT_MS:-}" ]; then detail+=", expected $(ui_fmt_ms "$UI_EXPECT_MS")"; fi
  if [ "$rc" = 0 ]; then
    _ui_line ok "$C_G" '✓' "$label" "$detail"
  else
    _ui_line FAIL "$C_R" '✗' "$label" "$detail"
    _ui_excerpt "$log"
    printf '%slog: %s%s\n' "$C_D" "$log" "$C_X"
  fi
  return "$rc"
}

ui_result() {  # ui_result ok|FAILED TEXT
  local status=$1; shift
  local el; el=$(ui_fmt_ms $(( $(ui_now_ms) - UI_T0 )))
  if [ "$status" = ok ]; then
    printf '%s%s%s %s (%s)\n' "$C_G" "result: ok" "$C_X" "$*" "$el"
  else
    printf '%s%s%s %s (%s)\n' "$C_R" "result: FAILED" "$C_X" "$*" "$el"
  fi
}
