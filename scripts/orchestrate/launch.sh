#!/usr/bin/env bash
# Starts one worker: main-checkout worktree, setup, detached agent, state entry.
# Usage: scripts/orchestrate/launch.sh [--no-setup] <slug> <type> <model> <prompt-file>
#   opus|sonnet|haiku use the matching CLI model; other values are OpenCode models.
#   UNI_BASE_BRANCH overrides the base branch (default release/v0.7).
#   Log: `<slug>.log` under the main checkout log directory.
set -euo pipefail

usage() {
    sed -n '2,6p' "$0" | sed 's/^# \{0,1\}//'
}

no_setup=0
if [ "${1:-}" = "--no-setup" ]; then
    no_setup=1
    shift
fi
if [ "$#" -ne 4 ]; then
    usage >&2
    exit 2
fi
slug="$1"
type="$2"
model="$3"
prompt_arg="$4"

[ -f "$prompt_arg" ] || { echo "no prompt file: $prompt_arg" >&2; exit 2; }
prompt_file="$(realpath "$prompt_arg")"

main="$(cd "$(git rev-parse --path-format=absolute --git-common-dir)/.." && pwd)"
worktree="$main/.worktrees/$slug"
branch="$type/$slug"
base="${UNI_BASE_BRANCH:-release/v0.7}"
log_dir="$main/.superpowers/logs"
log="$log_dir/$slug.log"

[ -e "$worktree" ] && { echo "worktree exists: $worktree" >&2; exit 1; }
mkdir -p "$log_dir"
git -C "$main" worktree add "$worktree" -b "$branch" "$base"

if [ "$no_setup" -eq 0 ]; then
    (cd "$worktree" && ./scripts/worktree-setup.sh)
fi

case "$model" in
    opus|sonnet|haiku)
        (
            cd "$worktree"
            setsid nohup claude -p --model "$model" \
                --allowedTools 'Read Edit Write Grep Glob Bash' \
                < "$prompt_file" > "$log" 2>&1 &
        )
        ;;
    *)
        (
            cd "$worktree"
            setsid nohup opencode run --auto -m "$model" \
                "$(cat "$prompt_file")" </dev/null > "$log" 2>&1 &
        )
        ;;
esac

"$main/scripts/orchestrate/state.py" add running \
    "$slug ($branch) on $model, log $log"
echo "launched $slug on $branch with $model"
