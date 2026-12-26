#!/usr/bin/env bash
# Proves a red run failed on an assertion, not on setup or syntax.
# Usage: scripts/red.sh backend "<doctest filter>"
#        scripts/red.sh frontend <test file relative to frontend/>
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
trap 'rm -f "$log"' EXIT

if [ -n "${UNI_RED_CMD:-}" ]; then
    # INFO: replaces the whole test run, including the backend build
    bash -c "$UNI_RED_CMD" >"$log" 2>&1
    code=$?
else
    case "$mode" in
        backend)
            if ! scripts/heavy.sh --nice 10 -- \
                    cmake --build --preset release --target uni_tests -- \
                    -j"${UNI_BUILD_JOBS:-4}" >"$log" 2>&1; then
                echo "NOT A RED: build error"
                grep -E 'error:|FAILED:|fatal error:' "$log" | head -5 || true
                exit 1
            fi
            scripts/heavy.sh -- ./build/Release/uni_tests "-tc=$target" >"$log" 2>&1
            code=$?
            ;;
        frontend)
            (
                cd frontend
                npm test -- "$target"
            ) >"$log" 2>&1
            code=$?
            ;;
    esac
fi

if [ "$mode" = "backend" ]; then
    if grep -qE 'test cases:[[:space:]]*0([^0-9]|$)|0 test cases' "$log"; then
        echo "NOT A RED: no test matched"
        exit 1
    fi
    if [ "$code" -eq 0 ]; then
        echo "NOT A RED: tests passed (exit 0)"
        exit 1
    fi
    if grep -qE 'CMake Error|fatal error:|undefined reference|No rule to make target|(^|: ?)error:' "$log"; then
        echo "NOT A RED: build error"
        exit 1
    fi
    if grep -qE '^TEST CASE: ' "$log" \
            && grep -qE '(^|: )(FATAL )?ERROR: (CHECK|REQUIRE)' "$log"; then
        echo "RED OK: assertion-level failure"
        grep -m3 -E '^TEST CASE: |(^|: )(FATAL )?ERROR: (CHECK|REQUIRE)' "$log" || true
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
    if grep -qE 'Build failed|Rollup failed' "$log"; then
        echo "NOT A RED: build error"
        exit 1
    fi
    if grep -qE 'Failed to resolve import|Failed to load url|Failed to parse source|Transform failed|Cannot find module|ERR_MODULE_NOT_FOUND|^[[:space:]]*SyntaxError|error TS[0-9]+' "$log"; then
        echo "NOT A RED: import, syntax or type error"
        exit 1
    fi
    if grep -qE 'AssertionError|TestingLibraryElementError' "$log"; then
        echo "RED OK: assertion-level failure"
        grep -m3 -E 'AssertionError|TestingLibraryElementError' "$log" || true
        exit 0
    fi
    if grep -qE '^[[:space:]]*(TypeError|ReferenceError):' "$log"; then
        echo "NOT A RED: import, syntax or type error"
        exit 1
    fi
fi

echo "NOT A RED: crashed without an assertion"
tail -5 "$log" | sed 's/^/  /'
exit 1
