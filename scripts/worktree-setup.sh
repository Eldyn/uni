#!/usr/bin/env bash
# Makes a fresh git worktree buildable and testable: conan dependencies, TLS
# certificates, runtime .env, frontend dependencies, generated contract files,
# the git hooks and the CMake configure step. Safe to re-run.
#
#   scripts/worktree-setup.sh            # from the worktree root
set -euo pipefail
cd "$(dirname "$0")/.."

umask 077
main_checkout="$(cd "$(git rev-parse --git-common-dir)/.." && pwd)"

log() { printf '\n== %s\n' "$*"; }

log "conan install"
conan install . -pr:a conan/release --build=missing

log "TLS certificates"
for file in cert.pem key.pem; do
    if [ -f "$file" ]; then continue; fi
    if [ -f "$main_checkout/$file" ]; then
        cp "$main_checkout/$file" "$file"
    fi
done
if [ ! -f cert.pem ] || [ ! -f key.pem ]; then
    openssl req -newkey rsa:2048 -nodes -x509 -days 365 \
        -keyout key.pem -out cert.pem -subj "/CN=localhost"
fi

log "runtime .env"
if [ ! -f .env ] && [ -f "$main_checkout/.env" ]; then
    cp "$main_checkout/.env" .env
    # A later line wins, so this worktree never binds the port of the owner's server.
    port=$((20000 + $(pwd | cksum | cut -d' ' -f1) % 10000))
    printf '\nPORT=%s\n' "$port" >> .env
    echo ".env copied from the main checkout with PORT=$port"
fi

log "frontend dependencies and generated files"
(cd frontend && npm ci --prefer-offline --no-audit --no-fund && npm run generate:contract)

log "git hooks"
scripts/install_hooks.sh

log "cmake configure"
cmake --preset conan-release

echo
echo "ready: nice cmake --build --preset release -- -j4 && ./build/Release/uni_tests"
