#!/usr/bin/env bash
# Formats only the frontend files this branch changed (against BASE, default
# release/v0.7) plus uncommitted ones. Never rewrites other files.
set -euo pipefail
cd "$(dirname "$0")/.."

base="${1:-release/v0.7}"
mapfile -t files < <(
    { git diff --name-only --diff-filter=ACMR "$base"...HEAD
      git diff --name-only --diff-filter=ACMR HEAD
      git ls-files --others --exclude-standard
    } | sort -u | grep -E '^frontend/(src|messages)/.*\.(ts|svelte|css|json)$' || true)
if [ "${#files[@]}" -eq 0 ]; then
    echo "no changed frontend files"
    exit 0
fi
(cd frontend && npx prettier --write "${files[@]#frontend/}")
