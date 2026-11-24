#!/usr/bin/env bash
# Runs cpplint (Google C++ style guide checker) and the repo's own pattern
# checks. Settings live in CPPLINT.cfg at the repo root.
#
#   scripts/lint_cpp.sh                 # all of src/ and include/
#   scripts/lint_cpp.sh --changed [BASE]  # only files changed since BASE
#                                          (default release/v0.7), plus
#                                          uncommitted files
set -euo pipefail
cd "$(dirname "$0")/.."

if ! command -v cpplint >/dev/null 2>&1; then
    echo "cpplint not found. Install it with: pip install --user cpplint" >&2
    exit 1
fi

method_call_pattern='(getMethod\(\)\s*[!=]=\s*")|("\s*[!=]=\s*[^;]*getMethod\(\))'
method_variable_pattern='(?<![.\w])method\s*[!=]=\s*"[A-Za-z]+"'
method_literal_exempt='^(include/common/http\.hpp|src/http_router\.cpp)$'

check_method_literals() {
    local status=0
    local file
    for file in "$@"; do
        if [[ "$file" =~ $method_literal_exempt ]]; then continue; fi
        if grep -nP "$method_call_pattern" "$file" /dev/null; then status=1; fi
        if grep -q 'getMethod' "$file" && grep -nP "$method_variable_pattern" "$file" /dev/null; then
            status=1
        fi
    done
    if [ "$status" -ne 0 ]; then
        echo "error: compare HTTP methods with http::IsGetMethod or http::IsReadMethod" >&2
        echo "       (a quoted literal misses the lowercase form uWebSockets can send)" >&2
    fi
    return "$status"
}

if [ "${1:-}" = "--changed" ]; then
    base="${2:-release/v0.7}"
    git rev-parse --verify -q "$base^{commit}" >/dev/null || {
        echo "base '$base' is not a commit" >&2
        exit 2
    }
    mapfile -t files < <(
        { git diff --name-only --diff-filter=ACMR "$base"...HEAD
          git diff --name-only --diff-filter=ACMR HEAD
          git ls-files --others --exclude-standard
        } | sort -u | grep -E '^(src|include)/.*\.(cpp|hpp|h)$' || true)
    if [ "${#files[@]}" -eq 0 ]; then
        echo "no changed C++ files"
        exit 0
    fi
    cpplint "${files[@]}"
    check_method_literals "${files[@]}"
else
    cpplint --recursive src include
    mapfile -t files < <(git ls-files 'src/*.cpp' 'src/*.hpp' 'include/*.hpp' 'include/*.h')
    check_method_literals "${files[@]}"
fi
