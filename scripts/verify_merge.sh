#!/usr/bin/env bash
# Verifies what the integration branch would become if this topic branch
# merged into it now: merges the integration branch into the working tree
# without committing, builds, runs the backend and frontend suites, then
# aborts the merge. The topic history stays untouched.
#
#   scripts/verify_merge.sh [INTEGRATION_BRANCH]   # default release/v0.7
#
# Prints only counts and failing names. Full logs go to $UNI_VERIFY_LOGS
# (default: a temporary folder named in the output). Exit 0 = both suites
# green. One run at a time: a lock stops two full builds from starting
# together.
set -euo pipefail
script_dir="$(cd "$(dirname "$0")" && pwd)"
cd "$script_dir/.."

integration="${1:-release/v0.7}"
jobs="${UNI_BUILD_JOBS:-4}"
logs="${UNI_VERIFY_LOGS:-$(mktemp -d -t uni-verify-XXXXXX)}"
mkdir -p "$logs"

topic="$(git rev-parse --abbrev-ref HEAD)"
if [ "$topic" = "$integration" ] || [ "$topic" = "HEAD" ]; then
    echo "run this from a topic branch, not '$topic'" >&2
    exit 2
fi
if [ -n "$(git status --porcelain --untracked-files=no)" ]; then
    echo "commit or discard tracked changes first" >&2
    exit 2
fi

lock="${UNI_BUILD_LOCK:-${XDG_RUNTIME_DIR:-/tmp}/uni-build.lock}"
if [ "${UNI_HEAVY_HELD:-}" != "$lock" ]; then
    status=0
    "$script_dir/heavy.sh" --timeout 7200 -- \
        "$script_dir/$(basename "$0")" "$@" || status=$?
    if [ "$status" -eq 75 ]; then
        echo "lock wait timed out" >&2
        exit 2
    fi
    exit "$status"
fi

git_dir="$(git rev-parse --git-dir)"
marker="$git_dir/uni-verify-running"
merge_started=0
cleanup() {
    rm -f "$marker"
    if [ "$merge_started" -eq 1 ] && [ -f "$git_dir/MERGE_HEAD" ]; then
        git merge --abort
    fi
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP

echo "merging $integration into $topic (not committed); do not commit or edit here until it ends"
touch "$marker"
merge_started=1
if ! git merge --no-ff --no-commit "$integration" >"$logs/merge.log" 2>&1; then
    echo "MERGE FAILED: resolve conflicts on the topic side first" >&2
    git diff --name-only --diff-filter=U >&2
    cat "$logs/merge.log" >&2
    exit 1
fi

status=0

echo "backend build"
if ! nice cmake --build --preset release -- -j"$jobs" >"$logs/build.log" 2>&1 9>&-; then
    echo "BUILD FAILED (log: $logs/build.log)" >&2
    grep -E 'error:|FAILED:' "$logs/build.log" | head -10 >&2 || true
    exit 1
fi

echo "backend tests"
./build/Release/uni_tests >"$logs/backend.log" 2>&1 9>&- || status=1
grep -E '^\[doctest\] (test cases|assertions):' "$logs/backend.log" || true
awk '/^TEST CASE:/ { name = $0 } /ERROR: / { print name }' "$logs/backend.log" |
    sort -u | sed -e 's/^TEST CASE: *//' -e 's/^/  FAIL /' || true

echo "frontend tests"
(
    cd frontend
    npm run generate:contract >"$logs/contract.log" 2>&1
    npm test >"$logs/frontend.log" 2>&1 9>&-
) || status=1
grep -E '^ +(Test Files|Tests) ' "$logs/frontend.log" || true
grep -E '^ FAIL ' "$logs/frontend.log" | sort -u | sed 's/^/ /' || true

if [ "$status" -eq 0 ]; then
    echo "VERIFIED: $topic + $integration is green (logs: $logs)"
else
    echo "RED: see failing names above (logs: $logs)" >&2
fi
exit "$status"
