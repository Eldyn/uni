#!/usr/bin/env bash
# Proves a red run failed on an assertion, not on setup or syntax.
# Usage: scripts/red.sh backend "<doctest filter>"
#        scripts/red.sh frontend <test file relative to frontend/>
# UNI_RED_TARGET selects the backend build target (default uni_tests).
# Exit 0 only when a test assertion fails.
set -uo pipefail
cd "$(dirname "$0")/.."

usage() {
    echo "usage: $0 backend <doctest filter>" >&2
    echo "       $0 frontend <test file relative to frontend/>" >&2
}

mode="${1:-}"
target="${2:-}"
if [ "$#" -ne 2 ] || [ -z "$target" ]; then
    usage
    exit 2
fi
case "$mode" in
    backend|frontend) ;;
    *) usage; exit 2 ;;
esac

log="$(mktemp "${TMPDIR:-/tmp}/red.XXXXXX.log")"
report="$(mktemp "${TMPDIR:-/tmp}/red.XXXXXX.json")"
trap 'rm -f "$log" "$report"' EXIT

lock_timeout_code=75

not_a_red() {
    echo "NOT A RED: $1"
    exit 1
}

build_backend() {
    # INFO: UNI_RED_CMD stands in for the test run, so it skips the real build
    if [ -n "${UNI_RED_BUILD_CMD:-}" ]; then
        bash -c "$UNI_RED_BUILD_CMD"
    elif [ -z "${UNI_RED_CMD:-}" ]; then
        scripts/heavy.sh --nice 10 -- \
            cmake --build --preset release \
            --target "${UNI_RED_TARGET:-uni_tests}" -- \
            -j"${UNI_BUILD_JOBS:-4}"
    fi
}

run_tests() {
    if [ -n "${UNI_RED_CMD:-}" ]; then
        UNI_RED_JSON="$report" bash -c "$UNI_RED_CMD"
    elif [ "$mode" = "backend" ]; then
        scripts/heavy.sh -- "./build/Release/${UNI_RED_TARGET:-uni_tests}" \
            "-tc=$target"
    else
        (
            cd frontend
            npm test -- "$target" --reporter=default --reporter=json \
                --outputFile.json="$report"
        )
    fi
}

# Prints the verdict of a vitest JSON report, then the first telling messages.
read_report() {
    python3 - "$report" <<'PY'
import json
import re
import sys

ASSERTION = re.compile(
    r"^(AssertionError|TestingLibraryElementError)\b|^Error: expect\(")
BROKEN = re.compile(r"^(TypeError|ReferenceError|SyntaxError)\b")

try:
    with open(sys.argv[1], encoding="utf-8") as handle:
        suites = json.load(handle)["testResults"]
except (OSError, ValueError, KeyError):
    print("missing")
    sys.exit()

failed = []
unloaded = False
for suite in suites:
    tests = [test for test in suite.get("assertionResults", [])
             if test.get("status") == "failed"]
    unloaded = unloaded or (suite.get("status") == "failed" and not tests)
    for test in tests:
        messages = test.get("failureMessages") or [""]
        plain = re.sub(r"\x1b\[[0-9;]*m", "", messages[0])
        failed.append((plain.splitlines() or [""])[0])

if unloaded or any(BROKEN.match(line) for line in failed):
    print("broken")
elif failed and all(ASSERTION.match(line) for line in failed):
    print("assertion")
else:
    print("other")
print("\n".join(failed[:3]))
PY
}

code=0
if [ "$mode" = "backend" ]; then
    build_backend >"$log" 2>&1
    build_code=$?
    [ "$build_code" -ne "$lock_timeout_code" ] || not_a_red "lock timeout"
    if [ "$build_code" -ne 0 ]; then
        echo "NOT A RED: build error"
        grep -E 'error:|FAILED:|fatal error:' "$log" | head -5 || true
        exit 1
    fi
fi
run_tests >"$log" 2>&1 || code=$?

if [ "$mode" = "backend" ]; then
    [ "$code" -ne "$lock_timeout_code" ] || not_a_red "lock timeout"
    if grep -qE '^\[doctest\] test cases:[[:space:]]*0([^0-9]|$)' "$log"; then
        echo "NOT A RED: no test matched"
        exit 1
    fi
    if [ "$code" -eq 0 ]; then
        echo "NOT A RED: tests passed (exit 0)"
        exit 1
    fi
    if grep -qE 'test case CRASHED|ERROR: .*THREW exception' "$log"; then
        echo "NOT A RED: crashed or threw an exception"
        grep -m3 -E 'CRASHED|THREW exception' "$log" | sed 's/^/  /'
        exit 1
    fi
    assertion='(^|: )(FATAL )?ERROR: (CHECK|REQUIRE).*is NOT correct'
    if grep -qE '^TEST CASE: ' "$log" && grep -qE "$assertion" "$log"; then
        echo "RED OK: assertion-level failure"
        grep -m3 -E "^TEST CASE: |$assertion" "$log" || true
        exit 0
    fi
else
    if grep -qiE 'No test files found|No test suite found|No tests found' "$log"; then
        echo "NOT A RED: no test matched"
        exit 1
    fi
    if [ "$code" -eq 0 ]; then
        echo "NOT A RED: tests passed (exit 0)"
        exit 1
    fi
    mapfile -t verdict < <(read_report)
    broken="import, syntax or type error"
    case "${verdict[0]}" in
        assertion)
            echo "RED OK: assertion-level failure"
            printf '%s\n' "${verdict[@]:1}"
            exit 0
            ;;
        broken) not_a_red "$broken" ;;
        missing)
            if grep -qE 'Failed to resolve import|Failed to load url|Failed to parse source|Transform failed|Cannot find module|ERR_MODULE_NOT_FOUND|^[[:space:]]*(SyntaxError|TypeError|ReferenceError)|error TS[0-9]+' "$log"; then
                not_a_red "$broken"
            fi
            ;;
    esac
fi

echo "NOT A RED: crashed without an assertion"
tail -5 "$log" | sed 's/^/  /'
exit 1
