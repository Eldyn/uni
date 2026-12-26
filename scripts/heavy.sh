#!/usr/bin/env bash
# Holds one flock around a heavy command so parallel runs never overlap.
# Usage: scripts/heavy.sh [--timeout SECONDS] [--nice N] -- <command> [args...]
set -uo pipefail

lock="${UNI_BUILD_LOCK:-${XDG_RUNTIME_DIR:-/tmp}/uni-build.lock}"
timeout_s=7200
nice_level=""

usage() {
    echo "usage: $0 [--timeout SECONDS] [--nice N] -- <command> [args...]"
    echo "  --timeout SECONDS  wait this long for the lock (default 7200)"
    echo "  --nice N           run the command under nice -n N"
    echo "  UNI_BUILD_LOCK     lock file (default ${XDG_RUNTIME_DIR:-/tmp}/uni-build.lock)"
    echo "  UNI_HEAVY_MEM_MAX  memory cap (default 16G, 0 turns it off)"
}

run_with_nice() {
    if [ -n "$nice_level" ]; then
        nice -n "$nice_level" "$@"
    else
        "$@"
    fi
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --help|-h) usage; exit 0 ;;
        --timeout)
            [ "$#" -ge 2 ] || { usage >&2; exit 2; }
            case "$2" in
                ''|*[!0-9]*) echo "heavy: bad --timeout value: $2" >&2; exit 2 ;;
            esac
            timeout_s="$2"
            shift 2
            ;;
        --nice)
            [ "$#" -ge 2 ] || { usage >&2; exit 2; }
            case "$2" in
                ''|*[!0-9]*) echo "heavy: bad --nice value: $2" >&2; exit 2 ;;
            esac
            nice_level="$2"
            shift 2
            ;;
        --) shift; break ;;
        *) usage >&2; exit 2 ;;
    esac
done

case "$timeout_s" in
    ''|*[!0-9]*) echo "heavy: bad --timeout value: $timeout_s" >&2; exit 2 ;;
esac
[ "$#" -gt 0 ] || { usage >&2; exit 2; }

# INFO: a wrapped script calls back in; the outer process already holds the
# lock for the whole tree, so taking it again would deadlock.
if [ "${UNI_HEAVY_HELD:-}" = "$lock" ]; then
    run_with_nice "$@"
    exit "$?"
fi

if ! { exec 9>"$lock"; } 2>/dev/null; then
    echo "heavy: cannot open lock file: $lock" >&2
    exit 2
fi

flock -n 9
wait_rc=$?
if [ "$wait_rc" -eq 1 ]; then
    echo "heavy: waiting for lock" >&2
    if ! flock -w "$timeout_s" 9; then
        echo "heavy: could not acquire the lock after ${timeout_s} s" >&2
        exit 75
    fi
elif [ "$wait_rc" -ne 0 ]; then
    echo "heavy: flock failed with exit $wait_rc on $lock" >&2
    exit 2
fi
export UNI_HEAVY_HELD="$lock"
echo "heavy: lock acquired" >&2

command=("$@")
if [ -n "$nice_level" ]; then
    command=(nice -n "$nice_level" "${command[@]}")
fi
mem_max="${UNI_HEAVY_MEM_MAX:-16G}"
if [ "$mem_max" != "0" ]; then
    if command -v systemd-run >/dev/null 2>&1 \
            && systemd-run --user --scope --quiet --collect \
                -p "MemoryMax=$mem_max" -p MemorySwapMax=0 -- true \
                >/dev/null 2>&1; then
        command=(systemd-run --user --scope --quiet --collect \
            -p "MemoryMax=$mem_max" -p MemorySwapMax=0 -- "${command[@]}")
    else
        echo "WARN: systemd-run --user --scope unavailable; running without a memory cap" >&2
    fi
fi

# INFO: a signal sent to this script must reach everything the command
# started, and the lock must outlive all of it.
child=""
pending=""
interrupted=0
signalled=()

process_tree() {
    local pid
    echo "$1"
    for pid in $(ps -o pid= --ppid "$1" 2>/dev/null); do
        process_tree "$pid"
    done
}

forward() {
    interrupted=1
    if [ -z "$child" ]; then
        pending="$1"
        return
    fi
    local tree
    mapfile -t tree < <(process_tree "$child")
    signalled+=("${tree[@]}")
    kill "-$1" "${tree[@]}" 2>/dev/null
}

trap 'forward TERM' TERM
trap 'forward INT' INT
trap 'forward HUP' HUP

# INFO: fd 9 is closed so that a daemon cannot keep the lock; bash ignores
# INT and QUIT in background jobs unless they are reset.
(
    trap - INT QUIT
    exec "${command[@]}"
) 9>&- <&0 &
child=$!
[ -z "$pending" ] || forward "$pending"

while :; do
    interrupted=0
    wait "$child"
    rc=$?
    [ "$interrupted" -eq 1 ] || break
done
for pid in "${signalled[@]}"; do
    while kill -0 "$pid" 2>/dev/null; do
        sleep 0.1
    done
done
echo "heavy: done rc=$rc" >&2
exit "$rc"
