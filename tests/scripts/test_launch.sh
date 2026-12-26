#!/usr/bin/env bash
# Checks orchestrate/launch.sh in a scratch repo with fake agent CLIs.
set -uo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"

failures=0
work="$(mktemp -d "${TMPDIR:-/tmp}/uni-launch-test.XXXXXX")"
repo="$work/repo"
cleanup() {
    local file
    for file in "$repo"/.superpowers/logs/*.pid; do
        [ -f "$file" ] && kill "$(cat "$file")" 2>/dev/null
    done
    rm -rf "$work"
}
trap cleanup EXIT

check() {
    local name="$1" want="$2" got="$3"
    if [ "$got" = "$want" ]; then
        echo "ok   $name"
    else
        echo "FAIL $name: want $want, got $got"
        failures=$((failures + 1))
    fi
}

git init -q -b release/v0.7 "$repo"
cd "$repo" || exit 1
git config user.email test@example.invalid
git config user.name test
git config core.hooksPath /dev/null
mkdir -p scripts/orchestrate
cp "$root/scripts/orchestrate/launch.sh" "$root/scripts/orchestrate/state.py" \
    scripts/orchestrate/
printf '#!/usr/bin/env bash\nexit 1\n' > scripts/worktree-setup.sh
chmod +x scripts/worktree-setup.sh
git add scripts
git commit -qm base

mkdir "$work/bin" "$work/elsewhere"
cat > "$work/bin/opencode" <<'FAKE'
#!/usr/bin/env bash
[ "${FAKE_AGENT:-}" = "dies" ] && exit 1
exec sleep 30
FAKE
chmod +x "$work/bin/opencode"
echo prompt > "$work/prompt"
export PATH="$work/bin:$PATH" UNI_SWARM="$work/swarm" UNI_LAUNCH_SETTLE=1
launch="$repo/scripts/orchestrate/launch.sh"
cd "$work/elsewhere" || exit 1

has() { grep -qF -- "$2" "$1" 2>/dev/null && echo yes || echo no; }

"$launch" --no-setup alive fix provider/model "$work/prompt" >"$work/out" 2>&1
check launches_from_outside_the_repo 0 "$?"
pid_file="$repo/.superpowers/logs/alive.pid"
check pid_file_names_live_agent yes \
    "$(kill -0 "$(cat "$pid_file" 2>/dev/null)" 2>/dev/null && echo yes || echo no)"
check live_agent_enters_state yes "$(has "$work/swarm/state.json" fix/alive)"

FAKE_AGENT=dies "$launch" --no-setup dead fix provider/model "$work/prompt" \
    >"$work/out" 2>&1
check dead_agent_fails 1 "$?"
check dead_agent_stays_out_of_state no "$(has "$work/swarm/state.json" fix/dead)"

"$launch" broken fix provider/model "$work/prompt" >"$work/out" 2>&1
check setup_failure_fails 1 "$?"
check setup_failure_prints_recovery yes "$(has "$work/out" "worktree remove")"

exit "$failures"
