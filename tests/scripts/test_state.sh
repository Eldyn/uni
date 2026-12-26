#!/usr/bin/env bash
# Tests scripts/orchestrate/state.py. Usage: tests/scripts/test_state.sh
set -uo pipefail
script="$(cd "$(dirname "$0")/../.." && pwd)/scripts/orchestrate/state.py"

failures=0
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

pass() { echo "ok   $1"; }
fail() { echo "FAIL $1"; failures=$((failures + 1)); }

git init -q "$work/repo"
cd "$work/repo" || exit 1

case_add_then_queue_shows_item() {
    local swarm="$work/swarm-add"
    local out
    UNI_SWARM="$swarm" UNI_HANDOFF="$work/handoff.md" \
        "$script" add running "worker one" || return 1
    out="$(UNI_SWARM="$swarm" UNI_HANDOFF="$work/handoff.md" "$script" queue)" || return 1
    grep -qF -- "worker one" <<<"$out" || return 1
    grep -qF -- "running (1)" <<<"$out" || return 1
}

case_write_twice_keeps_one_block() {
    local swarm="$work/swarm-write"
    local handoff="$work/handoff.md"
    printf '# Handoff\n' > "$handoff"
    UNI_SWARM="$swarm" UNI_HANDOFF="$handoff" "$script" add running "first worker" || return 1
    UNI_SWARM="$swarm" UNI_HANDOFF="$handoff" "$script" write >/dev/null || return 1
    UNI_SWARM="$swarm" UNI_HANDOFF="$handoff" "$script" set running "second worker" || return 1
    UNI_SWARM="$swarm" UNI_HANDOFF="$handoff" "$script" write >/dev/null || return 1
    grep -qF -- "- second worker" "$handoff" || return 1
    if grep -qF -- "- first worker" "$handoff"; then return 1; fi
    grep -qF -- "## Live state" "$handoff" || return 1
    [ "$(grep -cF -- '<!-- STATE:BEGIN -->' "$handoff")" -eq 1 ] || return 1
    [ "$(grep -cF -- '<!-- STATE:END -->' "$handoff")" -eq 1 ] || return 1
}

case_unknown_section_fails() {
    local swarm="$work/swarm-unknown"
    local handoff="$work/unknown-handoff.md"
    local err
    if err="$(UNI_SWARM="$swarm" UNI_HANDOFF="$handoff" \
            "$script" add bogus "text" 2>&1)"; then
        return 1
    fi
    grep -qF -- "unknown section" <<<"$err" || return 1
    if err="$(UNI_SWARM="$swarm" UNI_HANDOFF="$handoff" \
            "$script" set bogus "text" 2>&1)"; then
        return 1
    fi
    grep -qF -- "unknown section" <<<"$err" || return 1
    if err="$(UNI_SWARM="$swarm" UNI_HANDOFF="$handoff" \
            "$script" clear bogus 2>&1)"; then
        return 1
    fi
    grep -qF -- "unknown section" <<<"$err" || return 1
    [ ! -e "$swarm/state.json" ] || return 1
}

case_missing_handoff_fails() {
    local swarm="$work/swarm-missing"
    local handoff="$work/missing-handoff.md"
    local before
    if UNI_SWARM="$swarm" UNI_HANDOFF="$handoff" \
            "$script" write >/dev/null 2>&1; then
        return 1
    fi
    [ ! -e "$handoff" ] || return 1
    [ ! -e "$swarm/state.json" ] || return 1
    UNI_SWARM="$swarm" UNI_HANDOFF="$work/handoff.md" \
        "$script" add running "worker" || return 1
    before="$(cat "$swarm/state.json")" || return 1
    if UNI_SWARM="$swarm" UNI_HANDOFF="$handoff" \
            "$script" write >/dev/null 2>&1; then
        return 1
    fi
    [ ! -e "$handoff" ] || return 1
    [ "$(cat "$swarm/state.json")" = "$before" ] || return 1
}

for case_name in \
        add_then_queue_shows_item \
        write_twice_keeps_one_block \
        unknown_section_fails \
        missing_handoff_fails; do
    if "case_$case_name"; then
        pass "$case_name"
    else
        fail "$case_name"
    fi
done

exit "$((failures > 0))"
