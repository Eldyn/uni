# tests/load — real-socket load driver

`ramp.mjs` drives N concurrent bot-filled matches against a real `uni_server`
over real TLS WebSockets: guest auth, lobby create, bot fill, start, and a
restart on match end. It samples the server process from `/proc` once a second
and writes one JSON line per sample plus a summary.

Zero dependencies, Node >= 22 (built-in `fetch`, `tls`). A small RFC 6455 client
sits in the file because Node's `WebSocket` cannot send the `Cookie` header the
upgrade handler needs for `ws_token`.

## What it does not measure

The tick, bot-turn and loop-lag percentiles come from the server, not the
driver: with `UNI_TICK_METRICS=1` in the driver's environment the spawned
server inherits it and prints one `[Metrics]` window line every 10 s. The
driver pools the windows that fall inside each stage's hold and derives
p50/p99/max from the bucket counts (`tick_metrics.cpp` edges: tick and bot turn
50, 100, 250, 500, 1000, 2500, 5000, 10000, 25000, 50000 µs; loop lag 1, 2, 5,
10, 20, 50, 100 ms). Counts are per bucket, one value lands in the first bucket
whose edge holds it, so a percentile is an estimate inside its bucket and the
printed `le` bound is the conservative ceiling. Send statuses (ok /
backpressure / dropped), the max buffered amount and the `[DbWorker]` stall
WARNs are read from the same lines and the same span.

Without the flag the exact same build runs with one branch per action and no
clock read; the driver then prints the percentiles as unavailable instead of
guessing.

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
`SSL_CERT_PATH` and `SSL_KEY_PATH` in the environment (the certs come from
`scripts/worktree-setup.sh`). It records the PID it started and kills only that
PID. It never binds 9999 and never touches the owner's `.env`.

```bash
# plan and paced guest schedule only
node tests/load/ramp.mjs --dry-run --matches=10 --seats=16
node tests/load/ramp.mjs --dry-run --matches=20 --seats=4

# one full match, then one restart
node tests/load/ramp.mjs --matches=1 --seats=4 --warm=10 --hold=600 \
  --finish-after=2 --json=out/1x4.jsonl

# the acceptance shape: 5x16 then 10x16, 30 s warm and 120 s hold each
UNI_TICK_METRICS=1 node tests/load/ramp.mjs --stages=5,10 --seats=16 --warm=30 --hold=120 \
  --json=docs/handoffs/perf/load-2026-11-29-ramp-16.jsonl
```

`--base-url=https://127.0.0.1:PORT --pid=NNN` drives an already running server
instead of spawning one.

## Options

| Flag | Meaning |
|---|---|
| `--matches=N` | concurrent matches for one run (default 1) |
| `--seats=S` | seats per match, host included, 2..16 (default 4) |
| `--warm=S` / `--hold=S` | warm-up and measured hold in seconds |
| `--stages=5,10,20` | ramp: each stage adds matches, old ones keep running |
| `--finish-after=K` | end a stage once K more matches have finished |
| `--match-timeout=S` | flag a started match still running after S seconds |
| `--seed=N` | lobby name seed, so runs are repeatable |
| `--json=FILE` | append JSONL samples, events and the summary |
| `--trace` | add one line per `match_state_updated` frame summary |
| `--dry-run` | print the plan and the paced guest schedule, connect nothing |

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
stalls it.

## Guards, not capacity

Every rate limit is per client IP, so a single-machine run hits them before any
real capacity limit:

| guard | limit | first effect |
|---|---|---|
| `auth_bucket` | `POST /auth/guest` burst 10, refill 0.5/s | match 11 auth waits 2 s each |
| `max_conn_per_ip` | `MAX_CONN_PER_IP` default 10 | match 11 upgrade gets 429 |
| `ws_action_bucket` | WS actions burst 30, refill 15/s | actions slow down, then `rate_limited` |
| `max_lobbies` | `MAX_LOBBIES` default 200 | `lobby_create` refused |

The driver paces guest auth (burst then 2 s each) and every WS action (14/s,
burst 28) to stay under the bucket, and still records any guard that fires with
the match index. A guard is reported as a guard: it is not a capacity number and
the summary never counts it as one. Above 10 matches the connection cap is
expected to fire first; a higher stage needs a second source IP or a raised
guard, not a driver trick.

## What it prints

Per stage: a table row with matches × seats, peak RSS MB, CPU % of one core
(avg/peak), peak frames/s, max inter-frame gap, matches finished, and the guards
seen. Then a `[Metrics]` row per stage: pooled windows, tick µs and bot-turn µs
p50/p99(le)/max, loop-lag ms p99(le)/max, send statuses, max buffered amount and
stall WARNs. Then one line per guard with the match index.

JSONL record types: `config`, `sample` (1 Hz: rss, cpu, frames, bytes, frames/s,
bytes/s, max gap, matches, clients, guards), `match_end`, `summary` (with the
pooled `metrics` block), `stall`, `error`, `guard`, `final`, and with `--trace`
`frame` / `trace`.

## Reading a run

- RSS baseline is sampled before the first lobby; `rss_mb_idle` in the summary.
  The acceptance budget is idle + 32 MB for 10 × 16 seats.
- CPU % is the server process only, from `/proc/<pid>/stat`, normalised to one
  core (100 % = one full core).
- `frames` and `bytes` are counted per host socket, so they are the wire volume
  a real player in that seat would receive.
- A match that never finishes inside `--hold` is not a failure: the acceptance
  sample only needs the hold to be steady. Use `--finish-after` when the point
  of the run is a completed match.
