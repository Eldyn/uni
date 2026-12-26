#!/usr/bin/env bash
# Checks which command preflight.sh uses to probe each model, with fake CLIs.
set -uo pipefail
cd "$(dirname "$0")/../.."

failures=0
work="$(mktemp -d "${TMPDIR:-/tmp}/uni-preflight-test.XXXXXX")"
trap 'rm -rf "$work"' EXIT

mkdir "$work/bin"
for name in claude opencode; do
    cat > "$work/bin/$name" <<'FAKE'
#!/usr/bin/env bash
echo "$(basename "$0") $1 $2 $3" >> "$FAKE_CALLS"
FAKE
    chmod +x "$work/bin/$name"
done

check_probe() {
    local model="$1" want="$2" got
    : > "$work/calls"
    FAKE_CALLS="$work/calls" PATH="$work/bin:$PATH" \
        scripts/preflight.sh --models "$model" >/dev/null 2>&1
    got="$(cat "$work/calls")"
    if [ "$got" = "$want" ]; then
        echo "ok   probe $model"
    else
        echo "FAIL probe $model: want '$want', got '$got'"
        failures=$((failures + 1))
    fi
}

for model in opus sonnet haiku claude-opus-5-5; do
    check_probe "$model" "claude -p --model $model"
done
check_probe provider/model "opencode run -m provider/model"

exit "$failures"
