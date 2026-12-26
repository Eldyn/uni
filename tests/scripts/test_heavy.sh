#!/usr/bin/env bash
# Checks the heavy-command wrapper lock, re-entry, exit code and usage behaviour.
set -uo pipefail
cd "$(dirname "$0")/../.."

failures=0
lock="$(mktemp "${TMPDIR:-/tmp}/uni-heavy-test.XXXXXX")"
trap 'rm -f "$lock"' EXIT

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

exit "$failures"
