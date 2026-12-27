#!/usr/bin/env bash
# Runs every script test, continuing past failures; exit 1 when any failed.
set -uo pipefail
cd "$(dirname "$0")"

failed=()
for test_script in test_*.sh; do
    echo "== $test_script"
    timeout 120 bash "$test_script" || failed+=("$test_script")
done

if [ "${#failed[@]}" -gt 0 ]; then
    echo "FAILED: ${failed[*]}"
    exit 1
fi
