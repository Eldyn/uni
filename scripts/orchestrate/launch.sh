#!/usr/bin/env bash
# Starts one worker: main-checkout worktree, setup, detached agent, state entry.
# Usage: scripts/orchestrate/launch.sh [--no-setup] <slug> <type> <model> <prompt-file>
#   opus|sonnet|haiku use the matching CLI model; other values are OpenCode models.
#   UNI_BASE_BRANCH overrides the base branch (default release/v0.7).
#   Log `<slug>.log` and `<slug>.pid` go to the main checkout log directory.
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

script_dir="$(cd "$(dirname "$0")" && pwd)"
common_dir="$(git -C "$script_dir" rev-parse --path-format=absolute \
    --git-common-dir)"
main="$(cd "$common_dir/.." && pwd)"
worktree="$main/.worktrees/$slug"
branch="$type/$slug"
base="${UNI_BASE_BRANCH:-release/v0.7}"
log_dir="$main/.superpowers/logs"
log="$log_dir/$slug.log"
pid_file="$log_dir/$slug.pid"
settle_s="${UNI_LAUNCH_SETTLE:-5}"

print_recovery() {
    echo "to remove the worktree and launch again:" >&2
    echo "  git -C $main worktree remove --force $worktree" >&2
    echo "  git -C $main branch -d $branch" >&2
}

[ -e "$worktree" ] && { echo "worktree exists: $worktree" >&2; exit 1; }
mkdir -p "$log_dir"
git -C "$main" worktree add "$worktree" -b "$branch" "$base"

if [ "$no_setup" -eq 0 ]; then
    if ! (cd "$worktree" && ./scripts/worktree-setup.sh); then
        echo "worktree setup failed in $worktree" >&2
        print_recovery
        exit 1
    fi
fi

cd "$worktree"
case "$model" in
    opus|sonnet|haiku)
        setsid nohup claude -p --model "$model" \
            --allowedTools 'Read Edit Write Grep Glob Bash' \
            < "$prompt_file" > "$log" 2>&1 &
        ;;
    *)
        setsid nohup opencode run --auto -m "$model" \
            "$(cat "$prompt_file")" </dev/null > "$log" 2>&1 &
        ;;
esac
agent_pid=$!
echo "$agent_pid" > "$pid_file"

sleep "$settle_s"
if ! kill -0 "$agent_pid" 2>/dev/null; then
    echo "agent stopped within $settle_s s; see $log" >&2
    print_recovery
    exit 1
fi

"$script_dir/state.py" add running \
    "$slug ($branch) on $model, log $log"
echo "launched $slug on $branch with $model (pid $agent_pid)"
