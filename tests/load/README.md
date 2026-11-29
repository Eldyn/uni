# tests/load — real-socket load driver

`ramp.mjs` drives N concurrent bot-filled matches against a real `uni_server`
over real TLS WebSockets: guest auth, lobby create, bot fill, start, and a
restart on match end. It samples the server process from `/proc` once a second
and writes one JSON line per sample plus a per-stage summary.

Zero dependencies, Node >= 22 (`tls`, `https`). A small RFC 6455 client sits in
the file because Node's `WebSocket` cannot send the `Cookie` header the upgrade
handler needs for `ws_token`.

## What it measures

- `/proc/<pid>/status` and `/proc/<pid>/stat` once a second: `VmRSS`,
  `VmHWM` (high-water, reported as the peak), threads, and the CPU tick delta
  normalised to one core (100 % = one full core).
- `[Metrics]` windows from the server itself. The driver spawns with
  `UNI_TICK_METRICS=1` explicitly (never inherited by accident), so the server
  logs one window every 10 s and the driver pools the windows inside each
  stage's measured hold. `uni_match_tick_us` and `uni_bot_turn_us` come from
  bucket counts with edges 50, 100, 250, 500, 1000, 2500, 5000, 10000, 25000,
  50000 µs and a `+Inf` overflow bucket; `uni_loop_lag_ms` uses 1, 2, 5, 10, 20,
  50, 100 ms. A value lands once, in the first bucket whose edge holds it, so a
  percentile is an estimate inside its bucket and the printed `le` bound is the
  conservative ceiling. The same lines carry `sends{ok= backpressure= dropped=
  max_buffered= bytes=}`, one `kinds{...}` counter per broadcast kind, and the
  `[DbWorker]` stall WARNs (`UNI_DB_WORKER_STALL_MS`).
- Wire volume of the host socket only: frames and bytes received, the peak of
  the 1 s deltas, and the largest inter-frame gap inside each stage. Fragmented
  messages count every fragment, and control frames are counted separately.

The acceptance lines are the ones of the perf design (2.5): 0 stall WARN, 0
dropped, 0 disconnects, tick p99 < 10 ms, loop lag p99 < 20 ms, RSS <= idle +
32 MB, CPU < 50 % of one core. `--criteria=load` swaps in the load card's
failing list, where the per-process budget cannot hold at 1000 matches: 0 stall
WARN, 0 dropped or backpressured, 0 disconnects, tick and bot-turn p99 < 10 ms,
loop lag p99 < 20 ms, server RSS under `--server-rss-limit-mb`, and creation
inside `--create-limit-s`. A line whose input is missing is `n/a`, never a
guess; a stage stopped by a guard is `n/a` as a whole.

A bucket the `--rate-*` flags describe cannot fire: the pacer runs 5 % under
it. If a bucket does fire, or a rate flag and a `--server-env` value disagree,
the driver writes `FAIL rate_mismatch` and stops, because the flags no longer
describe the server.

## Create and hold

The build, the warm-up and the measured hold are counted separately. The create
row reports the wall time to build every match of the stage, the longest single
match build with its p50/p99, the driver's longest sample gap (its own event
loop), the server RSS at the end of the build, and the `[Metrics]` windows that
fell inside the build, so a mod scan or a lobby start cannot hide in the hold
numbers. The hold row is everything else.

## Exit codes and signals

| code | meaning |
|---|---|
| 0 | every stage completed and no failure was recorded |
| 1 | the driver could not start (bad flags, no binary, no cert, `--base-url` without `--pid`) |
| 2 | a stage stopped at a server guard (`MAX_CONN_PER_IP`); the guard is a limit, not capacity |
| 3 | harness failure: the server exited, a socket dropped, a match stalled, a restart ran out of retries, or a `/proc` sample failed |
| 130 / 143 / 129 | the driver got SIGINT / SIGTERM / SIGHUP |

Every failure is one `FAIL <cause>: <detail>` line on stderr and a
`failures` entry in the `final` record with the same cause. A `disconnect` is a
socket that closed after the upgrade; a refused upgrade at `MAX_CONN_PER_IP` is
`guard_refused`, not a disconnect.

`SIGINT`, `SIGTERM`, `SIGHUP`, `uncaughtException` and `unhandledRejection` are
installed **before** the server is spawned. They forward the termination to the
child's process group, wait for it, and remove the scratch folder, so a Ctrl-C
during the up-to-60 s start wait leaves no `uni_server` behind. The scratch
folder is kept only on a harness failure, and its path is printed.

## Build and run

The server must be built in the same worktree, one build at a time:

```bash
while pgrep -x ninja >/dev/null; do sleep 15; done
flock -w 7200 "${XDG_RUNTIME_DIR:-/tmp}/uni-build.lock" \
  nice cmake --build --preset release --target uni_server -- -j4
```

The driver starts its own server: a `mktemp -d` scratch folder with symlinks to
`avatar`, `mods`, `contract`, `scenes` and `public`, a temp SQLite DB, a free
port and no `.env`. It passes `JWT_SECRET`, `PASSWORD_PEPPER`, `CHAT_DM_KEY`,
`SSL_CERT_PATH` and `SSL_KEY_PATH` in the environment (the certs come
from `scripts/worktree-setup.sh`; the driver refuses to start without them). It
records the PID it started and signals only that PID's process group. It never
binds 9999 and never touches the owner's `.env`.

```bash
# plan and paced guest schedule only
node tests/load/ramp.mjs --dry-run --matches=10 --seats=16
node tests/load/ramp.mjs --dry-run --matches=20 --seats=4

# one full match, then one restart
node tests/load/ramp.mjs --matches=1 --seats=4 --warm=10 --hold=600 \
  --finish-after=2 --json=out/1x4.jsonl

# the acceptance shape: 5x16 then 10x16, 30 s warm and 120 s hold each
node tests/load/ramp.mjs --stages=5,10 --seats=16 --warm=30 --hold=120 \
  --json=docs/handoffs/perf/load-2026-11-29-ramp-16.jsonl

# render the report from the JSONL (no run, no hand-typed cells)
node tests/load/ramp.mjs --report=docs/handoffs/perf/load-2026-11-29-ramp-16.jsonl \
  > docs/handoffs/perf/load-2026-11-29-ramp-16.md
```

`--base-url=https://127.0.0.1:PORT --pid=NNN` drives an already running server
instead of spawning one. The TLS certificate is verified unless the host is
loopback, where the scratch self-signed certificate is expected; there is no
process-wide `NODE_TLS_REJECT_UNAUTHORIZED`.

## Options

| Flag | Meaning |
|---|---|
| `--matches=N` | concurrent matches for one run (default 1) |
| `--seats=S` | seats per match, host included, 2..16 (default 4) |
| `--warm=S` / `--hold=S` | warm-up and measured hold in seconds |
| `--stages=5,10,20` | ramp: each stage adds matches, old ones keep running |
| `--stage-matches=100,200` | ramp that stops at the first stage with a failed acceptance line, every failing line counted (cumulative like `--stages`) |
| `--rate-auth-burst=N` / `--rate-auth-rps=N` | the `RATE_AUTH_BURST` / `RATE_AUTH_RPS` the server runs with, so the pacer matches it |
| `--rate-ws-burst=N` / `--rate-ws-rps=N` | the `RATE_WS_BURST` / `RATE_WS_RPS` the server runs with |
| `--connect-rate=N` | WS upgrades per second, one second of burst, `0` = unpaced |
| `--stagger-ms=N` | delay between match starts while building a stage (default 50) |
| `--server-env=K=V` | environment for the spawned server, repeatable (`MAX_CONN_PER_IP=2000`) |
| `--server-rss-limit-mb=N` | abort the run when the server's RSS passes this (default 0 = off) |
| `--driver-rss-limit-mb=N` | abort the run when the driver's own RSS passes this (default 0 = off) |
| `--create-limit-s=N` | fail a stage whose creation takes longer than this (default 300) |
| `--criteria=design\|load` | acceptance lines: perf design 2.5, or the load card's failing list (default `design`) |
| `--finish-after=K` | end a stage once K more matches have finished |
| `--match-timeout=S` | flag a started match still running after S seconds |
| `--seed=N` | lobby name seed, so runs are repeatable |
| `--json=FILE` | write JSONL samples, events and summaries (truncates the file) |
| `--report=FILE[,FILE]` | render the markdown report from JSONL, run nothing |
| `--trace` | add one line per `match_state_updated` frame summary |
| `--dry-run` | print the plan and the paced guest schedule, connect nothing |
| `--start-delay=MS` | test hook: wait MS after the spawn before probing, to exercise the signal path |

## Seat count

`LobbyUpdateSettingsPayload` (`contract/asyncapi.yaml`) has no `max_players`,
but `LobbySettings` sanitises one, the server reads it from the settings patch,
and `lobby_create` carries no seat count. A 16-seat lobby therefore cannot be
created through a declared field. The driver sends the field
(`SEAT_COUNT_FIELD`) and then verifies the echo of `lobby.settings.max_players`
before it starts the match, so a server that ignores it fails the build with
`seat count not applied` instead of quietly running 4-seat matches. Adding the
field to the contract would remove the guess.

## Host policy (R2)

Each match has exactly one human: the guest that created the lobby, which
always holds a seat. That host draws and passes only — it never chooses a card:

- on its turn, `match_draw_card`;
- when a voluntary draw parks a play/keep choice for it, `match_keep_drawn`;
- when a response window offers it a seat, `match_window_response {pass:true}`;
- on `players_ready`, `match_client_ready`;
- on `match_over`, `lobby_start_match` after 1 s so the count stays constant.

Any prompt that needs a card decision is left to the server's AFK takeover
(15 s turn limit). A host that stops acting therefore slows a match but never
stalls it. Both restart retries are capped (6 × 750 ms) and reset on
`match_begin`; running out writes one `restart_failed` record and counts as a
stall instead of idling silently.

## Guards, not capacity

Every rate limit is per client IP, so a single-machine run hits them before any
real capacity limit:

| guard | limit | first effect |
|---|---|---|
| `auth_bucket` | `POST /auth/guest` burst 10, refill 0.5/s | the 10th guest waits 2 s |
| `max_conn_per_ip` | `MAX_CONN_PER_IP` default 10 | match 11 upgrade gets 429 |
| `ws_action_bucket` | WS actions burst 30, refill 15/s | actions slow down, then `rate_limited` |
| `max_lobbies` | `MAX_LOBBIES` default 200 | `lobby_create` refused |

The driver paces guest auth (burst 9, then one per 2 s) and every WS action
(14/s, burst 28) to stay under the bucket, and still records any guard that
fires with the stage and match index. A guard is reported as a guard: it is not
a capacity number and the summary never counts it as one. Above 10 matches the
connection cap is expected to fire first; a higher stage needs a second source
IP or a raised guard, not a driver trick.

A capacity run raises the caps instead of dodging them: pass the same values as
`--server-env` (the server it spawns) and as `--rate-*` (the pacer), and pass
`MAX_CONN_PER_IP` / `MAX_LOBBIES` as `--server-env` so the guard the driver
records is the guard the server enforces. The pacer then runs at 95 % of the
stated bucket. When only a rate flag is given, the driver sets the matching
`--server-env` itself; when both are given they must be equal.

```bash
node tests/load/ramp.mjs --matches=1000 --seats=4 --warm=30 --hold=120 \
  --criteria=load --connect-rate=40 --stagger-ms=10 \
  --server-rss-limit-mb=3072 --driver-rss-limit-mb=3072 \
  --server-env MAX_CONN_PER_IP=2000 --server-env MAX_LOBBIES=1200 \
  --rate-auth-burst=1200 --rate-auth-rps=500 \
  --rate-ws-burst=4000 --rate-ws-rps=2000 \
  --json=docs/handoffs/perf/load-2026-11-29-1000-a.jsonl
```

## What it prints

Per stage: a table row labelled by the matches that actually ran (`10x4 (20
asked)` when a guard stopped the build), matches × seats, RSS high-water and
idle, driver RSS peak, CPU % of one core (avg/peak), create seconds, peak
frames/s, frames and MB per *live* client, the largest inter-frame gap inside
the stage, matches finished, disconnects, guard refusals, guards, and a verdict.
Then a create-phase row (build seconds, longest single build and its p50/p99,
the driver's longest sample gap, RSS at the end of the build, the `[Metrics]`
windows inside the build). Then a `[Metrics]` row per hold (pooled windows,
tick/bot-turn µs, loop-lag ms p50/p99(le)/max, send statuses, max buffered,
stall WARNs) and the `kinds` counters. Then the acceptance lines per stage,
`first limit:` with the mechanism the summary shows, and `ceiling:`.

Every counter in a stage row is a difference between the value at that stage's
start and at its end, so stage 2 never includes stage 1 traffic. `--report`
renders the same tables from the JSONL, so a committed report cannot drift from
the run that produced it.

JSONL record types: `config` (command, commit, node, start time), `sample`
(1 Hz: `at_ms`, rss, hwm, cpu, cpu_ticks, frames, bytes, frames/s, bytes/s, max
gap, matches, clients, stage_index, phase `build`/`warm`/`hold`), `match_over`,
`summary` (per-stage counters and the pooled `metrics` block), `stall`,
`restart_failed`, `disconnect`, `action_refused`, `error`, `guard`,
`interrupted`, `final` (exit code, failure causes, guards, pacer waits), and
with `--trace` `frame` / `trace`.

## Reading a run

- RSS baseline is sampled before the first lobby; `rss_mb_idle` in the summary.
  The peak is `VmHWM`, so it is the process high-water, not a sampled instant.
  The acceptance budget is idle + 32 MB for 10 × 16 seats.
- CPU % is the server process only, from `/proc/<pid>/stat`, normalised to one
  core. The average is the tick delta over the whole hold, not the mean of the
  rounded 1 s samples.
- `frames` and `bytes` are counted per host socket, so they are the wire volume
  a real player in that seat would receive.
- A match that never finishes inside `--hold` is not a failure: the acceptance
  sample only needs the hold to be steady. Use `--finish-after` when the point
  of the run is a completed match.
- A stage row covers everything the stage did (build, warm, hold); the stage
  table's CPU and frames/s are the hold, the create table is the build, and the
  `[Metrics]` block covers only the hold.
- `--server-rss-limit-mb` aborts the run (`server_rss_limit`) before the host
  swaps; `--driver-rss-limit-mb` does the same for the driver, which holds one
  TLS socket and one match state per match. An abort is a harness failure: the
  scratch folder and the server log are kept.
- `max_buffered` is the high-water of the send buffer in the `sends` histogram;
  a `backpressure` count means a broadcast was buffered instead of written, a
  `dropped` count means it was discarded.
- `cannot_draw` is the one server refusal the driver expects: the host acted on
  a state frame the server had already moved past, and the next frame or the
  AFK timer settles the turn. It is counted as `action_refusals` (record type
  `action_refused`), not as a failure. Every other error code fails the run.
