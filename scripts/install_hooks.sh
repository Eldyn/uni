#!/usr/bin/env bash
# Points git at the tracked hooks. The setting is shared by every worktree of
# this clone; a worktree whose checkout has no .githooks folder runs no hooks.
set -euo pipefail
cd "$(dirname "$0")/.."
git config core.hooksPath .githooks
echo "hooks installed: core.hooksPath=.githooks"
