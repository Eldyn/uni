#!/usr/bin/env bash
# Read-only session check. Usage: scripts/preflight.sh [--models m1,m2]
set -uo pipefail
cd "$(dirname "$0")/.."

status=0
probe_models=""
if [ "${1:-}" = "--models" ]; then
    probe_models="${2:-}"
elif [ "$#" -gt 0 ]; then
    echo "usage: scripts/preflight.sh [--models m1,m2]" >&2
    exit 2
fi

echo "repo: $(pwd)"
echo "tip release/v0.7: $(git log -1 --format='%h %s' release/v0.7 2>/dev/null || echo missing)"
echo

echo "dirty tracked files:"
dirty="$(git status --porcelain --untracked-files=no)"
if [ -n "$dirty" ]; then
    echo "$dirty" | sed 's/^/  /'
    echo "  WARN: tracked changes present"
else
    echo "  clean"
fi
echo

echo "merge in progress:"
if [ -e "$(git rev-parse --git-path MERGE_HEAD)" ]; then
    echo "  ERROR: merge in progress"
    status=1
else
    echo "  none"
fi
echo

echo "worktrees:"
git worktree list | sed 's/^/  /'
if git worktree list --porcelain | grep -q '^prunable'; then
    echo "  prunable: yes"
    echo "  ERROR: prunable worktrees found: run git worktree prune"
    status=1
else
    echo "  prunable: none"
fi
echo

echo "generated contract:"
if [ -d frontend/src/lib/generated ] &&
        [ -n "$(ls -A frontend/src/lib/generated 2>/dev/null)" ]; then
    echo "  present"
else
    echo "  WARN: missing frontend/src/lib/generated: cd frontend && npm run generate:contract"
fi
echo

echo "git hooks:"
hooks_path="$(git config --get core.hooksPath || true)"
if [ "$hooks_path" = ".githooks" ]; then
    echo "  core.hooksPath: $hooks_path"
else
    echo "  WARN: core.hooksPath: ${hooks_path:-unset}; run scripts/install_hooks.sh"
fi
echo

echo "headroom proxy:"
if command -v ss >/dev/null 2>&1; then
    if ss -ltn 2>/dev/null | grep -q '127\.0\.0\.1:8787'; then
        echo "  listening on 127.0.0.1:8787"
    else
        echo "  WARN: 127.0.0.1:8787 is down"
    fi
elif timeout 1 bash -c 'exec 3<>/dev/tcp/127.0.0.1/8787' 2>/dev/null; then
    echo "  listening on 127.0.0.1:8787"
else
    echo "  WARN: 127.0.0.1:8787 is down"
fi
echo

if [ -n "$probe_models" ]; then
    echo "model probes:"
    IFS=',' read -r -a models <<<"$probe_models"
    for model in "${models[@]}"; do
        [ -n "$model" ] || continue
        case "$model" in
            opus|sonnet|haiku|claude-*) probe=(claude -p --model "$model") ;;
            *) probe=(opencode run -m "$model") ;;
        esac
        if timeout 90 "${probe[@]}" \
                "Reply with exactly: ok" </dev/null >/dev/null 2>&1; then
            echo "  ok: $model"
        else
            echo "  DEAD: $model"
            status=1
        fi
    done
    echo
fi

exit "$status"
