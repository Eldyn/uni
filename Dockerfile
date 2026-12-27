# syntax=docker/dockerfile:1

# =============================================================================
# Stage 1, Frontend (Svelte 5 / Vite) built with Node Alpine.
# Vite's outDir is "../public", so the bundle lands in /app/public.
# The schema generator reads the root contract/asyncapi.yaml, so it is copied too.
# =============================================================================
FROM node:22-alpine AS frontend
WORKDIR /app
COPY frontend/package.json frontend/package-lock.json ./frontend/
RUN cd frontend && npm ci
COPY frontend/ ./frontend/
COPY contract/ ./contract/
COPY avatar/ ./avatar/
COPY VERSION ./
RUN cd frontend && npm run build
# → /app/public

# =============================================================================
# Email copy: the backend compiles only the 'email_*' keys, so dropping every
# other UI string here keeps the compile layer cached across UI text changes.
# =============================================================================
FROM node:22-alpine AS email-messages
WORKDIR /messages
COPY frontend/messages/ ./
RUN node -e 'const fs = require("fs"); \
    for (const file of fs.readdirSync(".").filter((name) => name.endsWith(".json"))) { \
        const messages = Object.entries(JSON.parse(fs.readFileSync(file, "utf8"))); \
        const emails = messages.filter(([key]) => key.startsWith("email_")); \
        fs.writeFileSync(file, JSON.stringify(Object.fromEntries(emails))); \
    }'

# =============================================================================
# Stage 2, Backend builder (Ubuntu): Conan + CMake presets compile uni_server.
# =============================================================================
FROM ubuntu:24.04 AS backend
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential \
        cmake \
        ninja-build \
        git \
        pkg-config \
        ca-certificates \
        python3 \
        python3-pip \
        python3-yaml \
    && rm -rf /var/lib/apt/lists/*

# Conan (Ubuntu's Python is PEP 668 externally-managed → allow the install).
RUN pip3 install --break-system-packages --no-cache-dir conan==2.31.1

WORKDIR /app

# Resolve dependencies first so this layer is cached unless deps/profile change.
COPY conanfile.py ./
COPY conan.lock ./
COPY conan/ ./conan/
RUN conan profile detect \
    && conan install . -pr:a conan/release --build=missing

# Build the backend with the committed CMake presets.
# Default to plain HTTP: hosts like Render terminate TLS at the edge and proxy
# HTTP to the container. Override with --build-arg UNI_ENABLE_SSL=ON for a
# container that serves TLS directly (requires mounted cert + key).
ARG UNI_ENABLE_SSL=OFF
COPY CMakeLists.txt CMakePresets.json VERSION ./
COPY cmake/ ./cmake/
COPY contract/ ./contract/
COPY include/ ./include/
COPY src/ ./src/
COPY tools/uni_mods/ ./tools/uni_mods/
COPY tests/perf/ ./tests/perf/
COPY scripts/generate_contract_hpp.py scripts/generate_ws_hpp.py \
     scripts/generate_email_copy_hpp.py ./scripts/
COPY --from=email-messages /messages/ ./frontend/messages/
RUN cmake --preset conan-release -DUNI_ENABLE_SSL=${UNI_ENABLE_SSL} \
    -DUNI_PROD_BUILD=ON \
    -DUNI_BUILD_TESTS=OFF \
    && cmake --build --preset release --target uni_server
# → /app/build/Release/uni_server

# =============================================================================
# Stage 3, Content: the data files the server reads at run time.
# =============================================================================
FROM ubuntu:24.04 AS content
WORKDIR /app
COPY mods/ ./mods/
COPY avatar/catalogue/ ./avatar/catalogue/
COPY contract/ ./contract/

# Strip dev-only mods (mod.json "development_only": true, e.g. the test/bombs
# mod) so neither their content nor their assets reach the shipped image. The
# loader also skips them at runtime under UNI_PROD_BUILD; stripping them here
# keeps the bytes out of the image entirely.
RUN grep -rlE '"development_only"[[:space:]]*:[[:space:]]*true' /app/mods/*/mod.json 2>/dev/null \
    | xargs -r -n1 dirname | xargs -r rm -rf \
    && test ! -e /app/mods/test

# =============================================================================
# Stage 4, Runtime: pristine Ubuntu with only the binary + static frontend.
# All dependencies are statically linked by Conan, so only the C++ runtime
# library is needed.
# =============================================================================
FROM ubuntu:24.04 AS runtime
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        ca-certificates \
        libstdc++6 \
    && rm -rf /var/lib/apt/lists/*

# Created before the copies so that COPY --chown sets ownership once, without a
# recursive chown that would duplicate every file in a new layer. The data and
# certs folders are mount points (see compose volumes).
RUN useradd --system --uid 10001 --no-create-home --home-dir /app uni \
    && install -d -o uni -g uni /app /app/data /app/certs

WORKDIR /app

COPY --chown=uni:uni --from=backend  /app/build/Release/uni_server  /app/uni_server
# Mod content is served from the image (no bind mount in prod); dev-only mods
# were stripped in the content stage above.
COPY --chown=uni:uni --from=content  /app/mods                      /app/mods
# The server loads the avatar catalogue from the working directory at start
# (default `avatar/catalogue`), so it ships with the image like mods/.
COPY --chown=uni:uni --from=content  /app/avatar/catalogue          /app/avatar/catalogue
# The load-time semantic validator reads contract/schemas from the working
# directory, so without it the validator logs an error and skips its stages.
COPY --chown=uni:uni --from=content  /app/contract                  /app/contract
COPY --chown=uni:uni --from=frontend /app/public                    /app/public

# Defaults consumed by the C++ backend (overridable via compose).
ENV PORT=3000 \
    DB_PATH=/app/data/uni.sqlite \
    FRONTEND_PATH=/app/public \
    SSL_CERT_PATH=/app/certs/cert.pem \
    SSL_KEY_PATH=/app/certs/key.pem

EXPOSE 3000

USER uni

CMD ["/app/uni_server"]
