# 🛠️ Building UNI

The same commands work on Linux, macOS and Windows: CMake's native presets handle
the platform differences, so there are no OS-specific setup scripts.

For a fully reproducible production environment, see the Docker workflow in
[`README.md`](README.md#-docker) instead.

---

## Prerequisites

| Tool                                                   | Used for                                                   |
| ------------------------------------------------------ | ---------------------------------------------------------- |
| **C++23 compiler** (GCC ≥ 13 / Clang ≥ 16 / MSVC 2022) | backend                                                    |
| **CMake** ≥ 3.23                                       | backend configure/build (presets v3)                       |
| **Conan** 2.x                                          | backend dependencies                                       |
| **Ninja**                                              | backend generator (installed by Conan as a `tool_require`) |
| **Python 3** + `pip`                                   | installing Conan, contract codegen                         |
| **Node.js** + **npm**                                  | frontend only                                              |
| **OpenSSL** / **Git Bash**                             | generating local TLS certificates                          |

```bash
pip install --upgrade conan
```

---

## 1. Conan profile (one time)

```bash
conan profile detect
```

> ⚠️ Do **not** pass `--force`. `conan profile detect --force` overwrites your
> existing default profile, discarding any manual configuration. Plain
> `conan profile detect` only writes the profile if one does not already exist;
> if you already have a default profile, keep it as-is (this command will simply
> report that one exists).

---

## 2. Frontend

The Vite build writes the static bundle straight into the project-root's `public/` folder.

```bash
cd frontend
npm install
npm run build
cd ..
```

This produces `public/` at the repository root, the directory the backend serves
by default (`FRONTEND_PATH`, see below).

### Dev loop (`npm run watch`)

```bash
cd frontend
npm run watch   # vite build --watch --mode development, writes to ../public on every change
```

Run this alongside the server (`./build/Release/uni_server` in another terminal)
and set `STATIC_CACHE=0` in `.env` (see [§5](#5-runtime-configuration-environment-variables)).
`build/Release/public` is a symlink to the root `public/` (not a copy, see §4),
and with the cache off the server reads every request straight off disk, so a
saved frontend change shows up on the next browser refresh with no rebuild or
restart of the server itself.

### Test loop

```bash
cd frontend
npm run test:watch     # re-runs the affected tests on every save
npm run test:changed   # runs the tests related to the changes since release/v0.7
```

`test:changed` follows the import graph only, so it can miss a test that depends
on a file it reads another way. It is not a gate: run the full `npm test` before
a merge.

---

## 2a. New git worktree

Run `scripts/worktree-setup.sh` once in a fresh worktree. It runs the Conan
install, copies `cert.pem`, `key.pem` and `.env` from the main checkout (or
creates a certificate), installs the frontend dependencies, generates the
contract files, installs the git hooks (`.githooks/`) and configures CMake.

`core.hooksPath` is shared by every worktree of the clone and points at
`.githooks/` inside each worktree. A worktree or branch that has no `.githooks/`
folder runs no hooks and prints no warning.

The build copies `.env` next to `uni_server`. When that copy differs from the
`.env` in the folder the server starts in, the server logs a warning at boot.
Edit the `.env` at the repository root and rebuild.

`GET /internal/config` with the header `X-Deploy-Token` returns the feature
flags of a running server (Workshop on or off, email mode, open sign-up). It
holds no secret value.

---

## 3. Backend dependencies (Conan)

```bash
conan install . -pr:a conan/release --build=missing
```

This resolves and (if needed) builds the C++ dependencies and generates the
toolchain at `build/Release/generators/conan_toolchain.cmake`.

---

## 4. Configure & build (CMake presets)

```bash
cmake --preset conan-release      # configure
cmake --build --preset release    # build
```

- `conan-release`, configure preset: Ninja generator, Conan toolchain,
  `CMAKE_EXPORT_COMPILE_COMMANDS=ON` (for clangd/LSP), output in `build/Release`.
- `release`, build preset for the `conan-release` configuration.

The resulting binary is `build/Release/uni_server`. The build copies `cert.pem`,
`key.pem` and `.env` next to the executable, and symlinks `public/` there (not
a copy — a `sync_public` custom target re-links it on every `cmake --build`
invocation, but between invocations it's just a live pointer at the root
`public/`, so a `npm run watch` rebuild is visible immediately without
re-running CMake). Either way, the executable can be launched from either the
project root or `build/Release`.

### Targets

Each source compiles once into a static library; the executables link them.

| Target           | Kind       | Contents                                                                 |
| ---------------- | ---------- | ------------------------------------------------------------------------ |
| `uni_generated`  | interface  | codegen targets and the generated include directory                      |
| `uni_expr`       | static     | `src/match/expr`                                                         |
| `uni_cardschema` | static     | `src/match/cardschema`, links `uni_expr`                                 |
| `uni_base`       | static     | hashing, database, DB worker, tick metrics, workshop storage             |
| `uni_modload`    | static     | `src/match/modload`, `status_tokens`, links `uni_base`, `uni_cardschema` |
| `uni_match`      | static     | rest of `src/match`, links `uni_modload`; public `UNI_ENABLE_SSL`        |
| `uni_app`        | static     | rest of `src`, without `main.cpp` and `email_sender.cpp`, links `uni_match` |
| `uni_mods_core`  | static     | `tools/uni_mods` without `main.cpp`, links `uni_modload`                 |
| `uni_server`     | executable | `main.cpp`, `email_sender.cpp` with `UNI_HAS_LIBCURL=1`, links `uni_app` and libcurl |
| `uni_mods`       | executable | `tools/uni_mods/main.cpp`, links `uni_mods_core`                         |
| `uni_tests`      | executable | all test groups                                                          |
| `uni_tests_core`, `uni_tests_match`, `uni_tests_app` | executable | one test group each, `EXCLUDE_FROM_ALL`     |
| `uni_bench`, `uni_soak` | executable | perf harness, link `uni_match`                                  |

New sources in the globbed directories join their target without editing CMake.

### TLS vs plain HTTP (`UNI_ENABLE_SSL`)

uWebSockets bakes the SSL flag into its types, so the transport is chosen at
compile time. It defaults to **ON** (`uWS::SSLApp`, TLS with a local cert):

```bash
cmake --preset conan-release -DUNI_ENABLE_SSL=OFF   # plain HTTP (uWS::App)
```

Build with it **OFF** when a platform terminates TLS at its edge and proxies
plain HTTP to the container, e.g. **Render**, Fly, or any reverse proxy. The
frontend adapts automatically (`wss://` over HTTPS pages, `ws://` over HTTP).
The Docker image builds with `UNI_ENABLE_SSL=OFF` by default for this reason
(override via `--build-arg UNI_ENABLE_SSL=ON`).

### Unit tests (`UNI_BUILD_TESTS`)

Defaults to **ON**: configuring builds the `uni_tests` target (doctest) and
registers it with CTest. Keeping it on also writes the test translation units
into `compile_commands.json`, so clangd/LSP can resolve `<doctest/doctest.h>`
and give full diagnostics on the files under `tests/unit/`.

```bash
ctest --test-dir build/Release            # run the unit tests
cmake --build --preset release --target uni_server -j4   # server only, keep tests
cmake --preset conan-release -DUNI_BUILD_TESTS=OFF   # lighter configure, no tests
```

Building only the `uni_server` target skips compiling and linking `uni_tests`
for that invocation, with no reconfigure, so the tests stay available: use it
for a quick play-test build. Turn `UNI_BUILD_TESTS` **OFF** for a leaner
configure that drops the doctest dependency and the `uni_tests` target
altogether: use it for an image build or a build you will never test. The
trade-off is that editors lose IntelliSense on the test sources, since those
files no longer appear in the compile database.

The test sources are divided into three groups by the highest library they
need: `uni_tests_core` (core libraries), `uni_tests_match` (match engine) and
`uni_tests_app` (app). `uni_tests` holds every case. Build one group alone
with, for example:

```bash
cmake --build --preset release --target uni_tests_core -j4
```

The test binaries change to the source tree that holds them before the tests
run, so they can start from any directory.

In a Release build, the test object libraries use `UNI_TEST_OPT_LEVEL` (default `O1`) to reduce
compile time without slowing the suite. Pass `-DUNI_TEST_OPT_LEVEL=O3` or
`-DUNI_TEST_OPT_LEVEL=` to use the build type flag instead. CTest runs
`uni_tests` from the source root.

### ccache

When `ccache` is on `PATH` and no compiler launcher is set, configure sets the
launcher `${CMAKE_COMMAND} -E env CCACHE_BASEDIR=<source> CCACHE_NOHASHDIR=1 ccache`.
For GNU and Clang it also always adds both `-fmacro-prefix-map` options (the
absolute source dir and its path relative to the build dir, both to `.`), so
`__FILE__` stays under `./` and worktrees at the same commit share cache hits.
`CCACHE_NOHASHDIR=1` is set only for a Release build. ccache does not hash the
prefix-map values: after a change to them, build once with `CCACHE_RECACHE=1`.
Set `CMAKE_CXX_COMPILER_LAUNCHER` to use another launcher, or `CCACHE_DISABLE=1`
to bypass ccache. A first configure without ccache installed still works.

### CI caches and image builds

`test.yml` and `nightly.yml` cache the Conan packages (`~/.conan2/p`) under a
key made from the Conan version, the gcc major version, `conanfile.py`,
`conan.lock` and `conan/`. The cache is saved right after the install, so a red
test run keeps it. `test.yml` also keeps a ccache folder per ref; `nightly.yml`
builds without it. Pull requests read the caches and never write them.

`test.yml` runs the shell tests of the tooling scripts. Run them locally with
`tests/scripts/run_all.sh`.

The Docker backend stage copies only the inputs of `uni_server` and builds only
that target, so a new top-level source folder needs its own `COPY` line in the
`Dockerfile`. Of `frontend/messages/`, only the `email_*` keys reach that stage.
`deploy.yml` keeps the image layers in `ghcr.io/eldyn/uni-buildcache`: pushes to
`main` and `release/v0.7` write them, tag builds only read them.

---

## 5. Runtime configuration (environment variables)

The backend reads all paths from the environment, with local-friendly defaults:

| Variable        | Default                  | Purpose                           |
| --------------- | ------------------------ | --------------------------------- |
| `PORT`          | `9999`                   | listening port                    |
| `DB_PATH`       | `uni.sqlite`             | SQLite database file (cwd-relative) |
| `FRONTEND_PATH` | `public`                 | directory with the built frontend |
| `SSL_CERT_PATH` | `cert.pem`               | TLS certificate                   |
| `SSL_KEY_PATH`  | `key.pem`                | TLS private key                   |
| `STATIC_CACHE`  | `1`                      | pre-load every file under `FRONTEND_PATH` into memory at startup. Fast, but a file changed on disk afterwards needs a restart to be picked up. Set to `0` in dev (see the `npm run watch` loop in §2) so the server always reads straight off disk |
| `UNI_CONTENT_DIR` | `content`              | live shop content store (published versions and art). Must be a persistent mount. The server boots from its `active` version, then `last_good`, then the repo `avatar/catalogue` tree |
| `UNI_PUBLISH_TOKEN` | unset                | bearer secret for the `/content/admin/*` publish routes (at least 32 characters). While unset those routes answer 404 |
| `UNI_WORKSHOP_STAGE_MB` | `512`             | ceiling on the current staged copies. A publish or new version that would push them over it answers 413 `quota`; copies a lobby already staged stay, and copies no row names (orphans) are removed at restart and do not count. `0` turns the budget off; unset keeps the `512` default |
| `UNI_OPERATOR_USER_IDS` | unset            | comma-separated account ids that may use the `/workshop/moderation/*` routes (review queue, preview, approve, reject, takedown). Whitespace and junk entries are ignored; the list is read once at startup. Empty or unset means no operator, and every moderation route answers 404 to everyone |
| `UNI_MOD_REVIEW_TOKEN` | unset            | bearer secret for the script-only `/internal/mods/:id/review` and `/rollback` routes. While unset those routes answer 404. `review` takes `published`, `draft` or `blocked` (the last two need a `reason`) and `rollback` needs a `reason` too; each writes an audit row with actor 0 |
| `UNI_DB_WORKER_STALL_MS` | `10000`          | a single DB worker task running longer than this logs one `WARN` naming the task and the elapsed time. It watches only: nothing is cancelled or retried, so a wedged worker still hangs and one log line says which task did it. `0` turns the watchdog off |
| `UNI_TICK_METRICS` | `0`                    | `1` logs one `INFO` line every 10 s with two action histograms, the event loop lag histogram, send status counts, the max buffered amount and a per-kind table, then resets the window: `uni_match_tick_us` is client action cost, `uni_bot_turn_us` covers the bot, AFK-takeover and window-tick timers. `kinds{...:state_bytes=}` counts the payload bytes of the `match_state` snapshot fan-out only (uncompressed, dropped frames excluded), not the WebSocket frame. The line ends with `uni_pass_burst_us{...}` (time from the first action of a loop pass to the end of that pass, µs) and `pass_actions{passes= max= actions=}` (actions per pass: client actions plus bot, AFK and window-tick turns); the probe queues one `Loop::defer` per pass that has an action, none when idle. Read once at startup in every build, after `.env` is loaded. Off: one branch per action and per send, no clock read, no timer |

A published version goes live after the next restart. To dry-run a bundle
before staging it: `./build/Release/uni_server --validate-content bundle.json`
(`content:<sha256>` art is looked up in `UNI_CONTENT_DIR`).

Free Blanks (`GET /economy/blanks`, `POST /economy/blanks/claim`) are off by
default. The ad provider also rejects every proof until a real server-side
verifier exists, so turning the flag on grants nothing yet:

| Variable                   | Default | Purpose                                  |
| -------------------------- | ------- | ---------------------------------------- |
| `UNI_BLANKS_AD_ENABLED`    | `0`     | `1` lists and accepts claims for the `ad` provider |
| `UNI_BLANKS_AD_REWARD`     | `25`    | Blanks granted per claim                 |
| `UNI_BLANKS_AD_COOLDOWN_S` | `300`   | seconds between two claims               |
| `UNI_BLANKS_AD_DAILY_CAP`  | `5`     | claims per UTC day                       |

These can be set in the shell, injected by Docker Compose, or placed in a `.env`
file at the working directory.

### Local TLS certificate

```bash
openssl req -newkey rsa:2048 -nodes -x509 -days 365 \
  -keyout key.pem -out cert.pem \
  -subj "/C=IT/ST=Italy/L=Uniba/O=uni/CN=localhost"
```

### Secrets (`.env`)

```bash
printf 'JWT_SECRET=%s\nPASSWORD_PEPPER=%s\n' \
  "$(openssl rand -hex 32)" "$(openssl rand -hex 32)" > .env
```

---

## Run

```bash
./build/Release/uni_server
```

Open <https://localhost:9999> and accept the self-signed certificate warning.

### Profiling build (source maps, no minify)

The server serves the frontend from `FRONTEND_PATH` (default `public`), so a
profiling build can go to its own directory and leave the normal build alone.
Use `UNI_OUT_DIR` rather than `--outDir`: the asset hooks read the resolved
output directory, but `UNI_OUT_DIR` is the supported route and keeps hashing,
pruning and gzip on the same directory as Vite.

```bash
cd frontend && UNI_OUT_DIR=../build/perf-public npm run perf:build
cd .. && FRONTEND_PATH=build/perf-public ./build/Release/uni_server
```

`npm run perf:build` is `vite build --mode profile`: no minify, source maps
on, so a profile shows real function names. The normal `npm run build` stays
minified and emits no maps. `vite preview` is not an option here: it has no
backend, so no login and no match.

---

## Linting (backend)

Backend C++ follows the [Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html),
checked with [`cpplint`](https://github.com/cpplint/cpplint) (settings in `CPPLINT.cfg`).

```bash
pip install --user cpplint
scripts/lint_cpp.sh
```

`clang-format` settings live in `.clang-format` (Google base, 100-column limit
to match `CPPLINT.cfg`) for editor format-on-save; it is not run over the
whole tree in CI, so existing files keep their current formatting until
they're next edited.

CI runs the same check on every push/PR touching `src/` or `include/` (see
`.github/workflows/lint.yml`).
