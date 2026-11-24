#!/usr/bin/env bash
# Rewrites the pins that follow the shipped uni mod: the hash manifest and the
# golden event streams. Run it after an intended change under mods/uni, then
# review both diffs before commit.
set -euo pipefail
cd "$(dirname "$0")/.."

manifest=tests/fixtures/card_schema/fifth_color/uni_manifest.sha256
(cd . && find mods/uni -type f -print0 | LC_ALL=C sort -z | xargs -0 sha256sum) > "$manifest"
echo "wrote $(wc -l < "$manifest") entries to $manifest"

# The defs event carries the hash of every mod texts file, so the golden event
# streams move with the same change.
if [ -x build/Release/uni_tests ]; then
    UNI_UPDATE_GOLDEN=1 ./build/Release/uni_tests \
        -tc='event stream: a seeded bot match equals the golden file' >/dev/null
    echo "rewrote tests/fixtures/golden_event_stream"
else
    echo "build uni_tests, then run: UNI_UPDATE_GOLDEN=1 ./build/Release/uni_tests -tc='event stream*'"
fi
