#!/usr/bin/env bash
# Checks verify_merge.sh signal handling and lock timeout in a scratch repo.
set -uo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"

failures=0
work="$(mktemp -d "${TMPDIR:-/tmp}/uni-verify-test.XXXXXX")"
started=()
cleanup() {
    local pid
    for pid in "${started[@]}"; do kill -KILL "$pid" 2>/dev/null; done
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

unset UNI_HEAVY_HELD
export UNI_BUILD_LOCK="$work/lock"
export UNI_HEAVY_MEM_MAX=0

repo="$work/repo"
git init -q -b release/v0.7 "$repo"
cd "$repo" || exit 1
git config user.email test@example.invalid
git config user.name test
git config core.hooksPath /dev/null
mkdir scripts
cp "$root/scripts/verify_merge.sh" "$root/scripts/heavy.sh" scripts/
git add scripts
git commit -qm base
git switch -qc topic
git switch -q release/v0.7
echo change > other
git add other
git commit -qm other
git switch -q topic

mkdir "$work/bin" "$work/tmp"
cat > "$work/bin/cmake" <<'FAKE'
#!/usr/bin/env bash
echo $$ > "$FAKE_CMAKE_PID"
exec sleep 30
FAKE
chmod +x "$work/bin/cmake"

exec 7>"$work/lock"
flock -x 7
TMPDIR="$work/tmp" UNI_BUILD_LOCK_TIMEOUT=1 timeout 20 \
    scripts/verify_merge.sh >/dev/null 2>&1
check lock_timeout_exits_75 75 "$?"
check lock_timeout_leaves_no_log_folder "" "$(ls "$work/tmp")"
exec 7>&-

FAKE_CMAKE_PID="$work/cmake.pid" UNI_VERIFY_LOGS="$work/logs" \
    PATH="$work/bin:$PATH" scripts/verify_merge.sh >/dev/null 2>&1 &
pid=$!
started+=("$pid")
tries=0
until [ -s "$work/cmake.pid" ] || [ "$tries" -ge 100 ]; do
    tries=$((tries + 1))
    sleep 0.05
done
build="$(cat "$work/cmake.pid")"
started+=("$build")
kill -TERM "$pid"
wait "$pid"
check signal_exit_code 130 "$?"
check signal_stops_build gone \
    "$(kill -0 "$build" 2>/dev/null && echo alive || echo gone)"
check signal_aborts_merge no \
    "$([ -f .git/MERGE_HEAD ] && echo yes || echo no)"
check signal_frees_lock free \
    "$(flock -n "$work/lock" true && echo free || echo held)"

# INFO: a slow marker removal holds the cleanup open long enough for the
# second copy of the interrupt, forwarded by heavy.sh, to land inside it.
cat > "$work/bin/rm" <<FAKE
#!/usr/bin/env bash
case "\$*" in *uni-verify-running) sleep 0.3 ;; esac
exec $(command -v rm) "\$@"
FAKE
chmod +x "$work/bin/rm"

for run in 1 2 3; do
    : > "$work/cmake.pid"
    # INFO: a non-interactive shell starts background jobs with INT ignored,
    # and setsid keeps the group signal away from this test.
    FAKE_CMAKE_PID="$work/cmake.pid" UNI_VERIFY_LOGS="$work/logs" \
        PATH="$work/bin:$PATH" setsid env --default-signal=INT \
        scripts/verify_merge.sh >/dev/null 2>&1 &
    pid=$!
    started+=("$pid")
    tries=0
    until [ -s "$work/cmake.pid" ] || [ "$tries" -ge 100 ]; do
        tries=$((tries + 1))
        sleep 0.05
    done
    started+=("$(cat "$work/cmake.pid")")
    kill -INT -- "-$pid"
    wait "$pid"
    check "group_int_${run}_exit_code" 130 "$?"
    check "group_int_${run}_aborts_merge" no \
        "$([ -f .git/MERGE_HEAD ] && echo yes || echo no)"
    [ ! -f .git/MERGE_HEAD ] || git merge --abort
done

exit "$failures"
