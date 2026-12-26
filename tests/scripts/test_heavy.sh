#!/usr/bin/env bash
# Checks the heavy-command wrapper lock, re-entry, exit code and usage behaviour.
set -uo pipefail
cd "$(dirname "$0")/../.."

failures=0
lock="$(mktemp "${TMPDIR:-/tmp}/uni-heavy-test.XXXXXX")"
work="$(mktemp -d "${TMPDIR:-/tmp}/uni-heavy-work.XXXXXX")"
started=()
cleanup() {
    local pid
    for pid in "${started[@]}"; do kill -KILL "$pid" 2>/dev/null; done
    rm -rf "$lock" "$work"
}
trap cleanup EXIT

unset UNI_HEAVY_HELD
export UNI_BUILD_LOCK="$lock"
export UNI_HEAVY_MEM_MAX=0

check() {
    local name="$1" want="$2" got="$3"
    if [ "$got" = "$want" ]; then
        echo "ok   $name"
    else
        echo "FAIL $name: want $want, got $got"
        failures=$((failures + 1))
    fi
}

scripts/heavy.sh -- false >/dev/null 2>&1
check passes_exit_code 1 "$?"

scripts/heavy.sh --timeout 2 -- \
    scripts/heavy.sh --timeout 1 -- true >/dev/null 2>&1
check nested_call_does_not_block 0 "$?"

exec 7>"$lock"
flock -x 7
scripts/heavy.sh --timeout 1 -- true >/dev/null 2>&1
check held_lock_times_out 75 "$?"
exec 7>&-

scripts/heavy.sh --nice nope -- true >/dev/null 2>&1
check bad_nice_is_usage 2 "$?"

wait_for() {
    local tries=0
    until [ -s "$1" ]; do
        tries=$((tries + 1))
        [ "$tries" -lt 100 ] || return 1
        sleep 0.05
    done
}

lock_state() {
    if flock -n "$lock" true; then echo free; else echo held; fi
}

alive_state() {
    if kill -0 "$1" 2>/dev/null; then echo alive; else echo gone; fi
}

UNI_DAEMON_PID="$work/daemon.pid" scripts/heavy.sh -- bash -c \
    'setsid sleep 30 >/dev/null 2>&1 & echo $! > "$UNI_DAEMON_PID"' >/dev/null 2>&1
wait_for "$work/daemon.pid" && started+=("$(cat "$work/daemon.pid")")
scripts/heavy.sh --timeout 1 -- true >/dev/null 2>&1
check daemon_does_not_keep_lock 0 "$?"

check stdin_reaches_command hello \
    "$(echo hello | scripts/heavy.sh -- cat 2>/dev/null)"

cat > "$work/slow.sh" <<'SLOW'
work="$1"
finish() {
    sleep 1
    echo finished > "$work/finished"
    exit 7
}
trap finish "$2"
bash -c 'trap - INT; echo $$ > "$1/grandchild.pid"; exec sleep 30' _ "$work" &
echo ready > "$work/ready"
wait
SLOW

signal_case() {
    local signal="$1" pid grandchild
    rm -f "$work/ready" "$work/finished" "$work/grandchild.pid"
    # INFO: job control keeps INT from being ignored in the background job
    set -m
    scripts/heavy.sh -- bash "$work/slow.sh" "$work" "$signal" >/dev/null 2>&1 &
    pid=$!
    set +m
    started+=("$pid")
    wait_for "$work/ready"
    wait_for "$work/grandchild.pid"
    grandchild="$(cat "$work/grandchild.pid")"
    started+=("$grandchild")
    kill "-$signal" "$pid"
    sleep 0.4
    check "${signal}_keeps_lock_while_command_runs" held "$(lock_state)"
    wait "$pid"
    check "${signal}_keeps_exit_code" 7 "$?"
    check "${signal}_waits_for_command" yes \
        "$([ -f "$work/finished" ] && echo yes || echo no)"
    check "${signal}_reaches_process_tree" gone "$(alive_state "$grandchild")"
    check "${signal}_frees_lock_afterwards" free "$(lock_state)"
}

signal_case TERM
signal_case HUP
signal_case INT

exit "$failures"
