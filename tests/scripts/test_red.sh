#!/usr/bin/env bash
# Checks that scripts/red.sh accepts only assertion-level failures as red.
set -uo pipefail
cd "$(dirname "$0")/../.."

failures=0

run_case() {
    local name="$1" mode="$2" target="$3" cmd="$4" want="$5" needle="$6"
    local output status
    output="$(UNI_RED_CMD="$cmd" scripts/red.sh "$mode" "$target" 2>&1)"
    status=$?
    if [ "$status" = "$want" ] && printf '%s' "$output" | grep -qF -- "$needle"; then
        echo "ok   $name"
    else
        echo "FAIL $name: want exit $want with '$needle', got exit $status"
        printf '%s\n' "$output" | sed 's/^/  /'
        failures=$((failures + 1))
    fi
}

run_case assertion_failure backend "workshop*" \
    "printf 'TEST CASE:  case\ntests/unit/example_test.cpp:10: ERROR: CHECK( 1 == 2 ) is NOT correct!\ntests/unit/example_test.cpp:12: FATAL ERROR: REQUIRE( true ) is NOT correct!\n[doctest] test cases: 1 | 0 passed | 1 failed\n'; exit 1" \
    0 "RED OK: assertion-level failure"

run_case frontend_assertion_failure frontend "src/lib/example.test.ts" \
    "printf ' FAIL  src/lib/example.test.ts > suite > case\nAssertionError: expected 1 to be 2\n Test Files  1 failed (1)\n'; exit 1" \
    0 "RED OK: assertion-level failure"

run_case tests_passed backend "workshop*" \
    "printf '[doctest] test cases: 1 | 1 passed | 0 failed\n'; exit 0" \
    1 "NOT A RED: tests passed"

run_case no_test_matched backend "absent*" \
    "printf '[doctest] test cases: 0 | 0 passed | 0 failed\n'; exit 0" \
    1 "NOT A RED: no test matched"

run_case frontend_no_test_matched frontend "src/lib/absent.test.ts" \
    "printf 'No test files found, exiting with code 1\n'; exit 1" \
    1 "NOT A RED: no test matched"

run_case build_error backend "workshop*" \
    "printf 'src/a.cpp:1:1: error: expected ;\n'; exit 2" \
    1 "NOT A RED: build error"

run_case syntax_error frontend "src/lib/example.test.ts" \
    "printf ' FAIL  src/lib/example.test.ts\nSyntaxError: Unexpected token\n'; exit 1" \
    1 "NOT A RED: import, syntax or type error"

run_case crash_without_assertion backend "workshop*" \
    "printf 'Segmentation fault (core dumped)\n'; exit 139" \
    1 "NOT A RED: crashed without an assertion"

exit "$failures"
