#!/usr/bin/env bash
# Checks that scripts/red.sh accepts only assertion-level failures as red.
set -uo pipefail
cd "$(dirname "$0")/../.."

failures=0
work="$(mktemp -d "${TMPDIR:-/tmp}/uni-red-target.XXXXXX")"
trap 'rm -rf "$work"' EXIT

run_case() {
    local name="$1" mode="$2" target="$3" cmd="$4" want="$5" needle="$6"
    local build_cmd="${7:-}"
    local output status
    output="$(UNI_RED_CMD="$cmd" UNI_RED_BUILD_CMD="$build_cmd" \
        scripts/red.sh "$mode" "$target" 2>&1)"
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

# Prints a command that writes a vitest JSON report with one failed test per
# message, then fails like vitest does.
vitest_report() {
    local report
    report="$(python3 - "$@" <<'PY'
import json
import sys

tests = [{"status": "failed", "fullName": f"case {index}",
          "failureMessages": [message.replace("\\n", "\n")]}
         for index, message in enumerate(sys.argv[1:])]
print(json.dumps({"numTotalTests": len(tests), "testResults": [
    {"name": "example.test.ts", "status": "failed", "message": "",
     "assertionResults": tests}]}))
PY
)"
    printf 'printf %%s %q > "$UNI_RED_JSON"; exit 1' "$report"
}

run_case frontend_assertion_failure frontend "src/lib/example.test.ts" \
    "$(vitest_report 'AssertionError: expected 1 to be 2')" \
    0 "RED OK: assertion-level failure"

run_case frontend_jest_dom_failure frontend "src/lib/example.test.ts" \
    "$(vitest_report 'Error: expect(element).toBeInTheDocument()\n    at x')" \
    0 "RED OK: assertion-level failure"

run_case frontend_coloured_jest_dom_failure frontend "src/lib/example.test.ts" \
    "$(vitest_report $'Error: \e[2mexpect(\e[22melement).toBeVisible()')" \
    0 "RED OK: assertion-level failure"

run_case frontend_type_error_with_assertion_in_stderr frontend "x.test.ts" \
    "echo 'stderr: AssertionError logged by the code'; $(vitest_report \
        'TypeError: x is not a function')" \
    1 "NOT A RED: import, syntax or type error"

run_case frontend_one_reference_error_among_assertions frontend "x.test.ts" \
    "$(vitest_report 'AssertionError: expected 1 to be 2' \
        'ReferenceError: y is not defined')" \
    1 "NOT A RED: import, syntax or type error"

run_case frontend_plain_error frontend "x.test.ts" \
    "$(vitest_report 'Error: boom\n at AssertionError.ts:1')" \
    1 "NOT A RED: crashed without an assertion"

run_case frontend_suite_load_failure frontend "x.test.ts" \
    "printf '%s' '{\"numTotalTests\":0,\"testResults\":[{\"status\":\"failed\",\"message\":\"Failed to resolve import\",\"assertionResults\":[]}]}' > \"\$UNI_RED_JSON\"; exit 1" \
    1 "NOT A RED: import, syntax or type error"

run_case frontend_text_without_report frontend "x.test.ts" \
    "printf 'AssertionError: only text\n'; exit 1" \
    1 "NOT A RED: crashed without an assertion"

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
    "true" 1 "NOT A RED: build error" \
    "printf 'src/a.cpp:1:1: error: expected ;\n'; exit 2"

run_case build_lock_timeout backend "workshop*" \
    "true" 1 "NOT A RED: lock timeout" "exit 75"

run_case run_lock_timeout backend "workshop*" \
    "exit 75" 1 "NOT A RED: lock timeout"

run_case error_text_in_test_output backend "workshop*" \
    "printf 'log: error: expected rejection\nCMake Error text\nTEST CASE:  case\na.cpp:1: ERROR: CHECK( 1 == 2 ) is NOT correct!\n[doctest] test cases: 10 | 9 passed | 1 failed\n'; exit 1" \
    0 "RED OK: assertion-level failure"

run_case crashed_test_case backend "workshop*" \
    "printf 'TEST CASE:  case\na.cpp:1: ERROR: CHECK( 1 == 2 ) is NOT correct!\na.cpp:2: FATAL ERROR: test case CRASHED: SIGSEGV\n'; exit 139" \
    1 "NOT A RED: crashed"

run_case thrown_exception backend "workshop*" \
    "printf 'TEST CASE:  case\na.cpp:1: ERROR: CHECK( f() == 2 ) THREW exception: \"boom\"\n'; exit 1" \
    1 "NOT A RED: crashed"

run_case test_case_threw backend "workshop*" \
    "printf 'TEST CASE:  case\na.cpp:1: ERROR: CHECK( x ) is NOT correct!\na.cpp:1: ERROR: test case THREW exception: boom\n'; exit 1" \
    1 "NOT A RED: crashed"

run_case syntax_error frontend "src/lib/example.test.ts" \
    "printf ' FAIL  src/lib/example.test.ts\nSyntaxError: Unexpected token\n'; exit 1" \
    1 "NOT A RED: import, syntax or type error"

run_case crash_without_assertion backend "workshop*" \
    "printf 'Segmentation fault (core dumped)\n'; exit 139" \
    1 "NOT A RED: crashed without an assertion"

mkdir -p "$work/bin"
cat > "$work/bin/cmake" <<'FAKE'
#!/usr/bin/env bash
printf '%s\n' "$@" > "$UNI_RED_TARGET_LOG"
echo "src/a.cpp:1:1: error: expected ;" >&2
exit 2
FAKE
chmod +x "$work/bin/cmake"

run_target_case() {
    local name="$1" target="$2" want="$3"
    local log="$work/$name.args"
    local output status
    if [ -n "$target" ]; then
        output="$(PATH="$work/bin:$PATH" UNI_RED_TARGET="$target" \
            UNI_RED_TARGET_LOG="$log" UNI_BUILD_LOCK="$work/lock" \
            UNI_HEAVY_MEM_MAX=0 UNI_BUILD_JOBS=3 \
            scripts/red.sh backend "workshop*" 2>&1)"
    else
        output="$(env -u UNI_RED_TARGET PATH="$work/bin:$PATH" \
            UNI_RED_TARGET_LOG="$log" UNI_BUILD_LOCK="$work/lock" \
            UNI_HEAVY_MEM_MAX=0 UNI_BUILD_JOBS=3 \
            scripts/red.sh backend "workshop*" 2>&1)"
    fi
    status=$?
    if [ "$status" = 1 ] &&
        printf '%s' "$output" | grep -qF -- "NOT A RED: build error" &&
        grep -qxF -- "$want" "$log"; then
        echo "ok   $name"
    else
        echo "FAIL $name: want exit 1 and target $want, got exit $status"
        printf '%s\n' "$output" | sed 's/^/  /'
        [ -f "$log" ] && sed 's/^/  args: /' "$log"
        failures=$((failures + 1))
    fi
}

run_target_case default_target "" "uni_tests"
run_target_case custom_target "uni_tests_core" "uni_tests_core"

# INFO: red.sh works from the tree that holds it, so a copy runs fake binaries
mkdir -p "$work/tree/scripts" "$work/tree/build/Release"
cp scripts/red.sh scripts/heavy.sh "$work/tree/scripts/"
printf '#!/usr/bin/env bash\nexit 0\n' > "$work/bin/cmake"
for binary in uni_tests uni_tests_core; do
    cat > "$work/tree/build/Release/$binary" <<'FAKE'
#!/usr/bin/env bash
basename "$0" > "$UNI_RED_BINARY_LOG"
printf 'TEST CASE:  case\na.cpp:1: ERROR: CHECK( 1 == 2 ) is NOT correct!\n'
exit 1
FAKE
    chmod +x "$work/tree/build/Release/$binary"
done

run_binary_case() {
    local name="$1" target="$2" want="$3"
    local log="$work/$name.binary"
    local output status
    output="$(PATH="$work/bin:$PATH" UNI_RED_TARGET="$target" \
        UNI_RED_BINARY_LOG="$log" UNI_BUILD_LOCK="$work/lock" \
        UNI_HEAVY_MEM_MAX=0 "$work/tree/scripts/red.sh" backend "case" 2>&1)"
    status=$?
    if [ "$status" = 0 ] && grep -qxF -- "$want" "$log" 2>/dev/null; then
        echo "ok   $name"
    else
        echo "FAIL $name: want exit 0 and binary $want, got exit $status"
        printf '%s\n' "$output" | sed 's/^/  /'
        [ -f "$log" ] && sed 's/^/  ran: /' "$log"
        failures=$((failures + 1))
    fi
}

run_binary_case default_binary "" "uni_tests"
run_binary_case custom_binary "uni_tests_core" "uni_tests_core"

exit "$failures"
