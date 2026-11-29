#!/usr/bin/env node
// Real-socket load driver for UNI. Node >= 22, zero dependencies.
//
// One guest, one WebSocket and one lobby per concurrent match. The host seat
// never chooses a card: it draws, keeps a parked play/keep draw, or passes a
// window the protocol offers. Everything else is bots and the turn timer.
//
//   node tests/load/ramp.mjs --matches=10 --seats=16 --warm=20 --hold=60 \
//     --json=docs/handoffs/perf/load-2026-11-29-10x16.jsonl
//
// See tests/load/README.md for the stages, the guards and the numbers this
// prints. With `UNI_TICK_METRICS=1` in the driver's environment the server
// prints one `[Metrics]` window line every 10 s; this driver pools those
// windows over each stage's hold and reports the tick, bot-turn and loop-lag
// percentiles next to the `/proc` numbers.

import { spawn, execFileSync } from "node:child_process";
import crypto from "node:crypto";
import fs from "node:fs";
import net from "node:net";
import os from "node:os";
import path from "node:path";
import tls from "node:tls";
import { fileURLToPath } from "node:url";

// ---------------------------------------------------------------------------
// CLI
// ---------------------------------------------------------------------------

const USAGE = `usage: node tests/load/ramp.mjs [options]

  --matches=N        concurrent matches for a single run (default 1)
  --seats=S          seats per match, host included (default 4)
  --warm=SECONDS     warm-up before the measured hold (default 20)
  --hold=SECONDS     measured hold per stage (default 60)
  --seed=N           guest/bot name seed (default 7)
  --json=FILE        append JSONL samples + summary here
  --dry-run          print the plan and the paced guest schedule, connect nothing
  --stages=A,B,C     ramp stages; each adds matches and keeps the old ones
  --base-url=URL     drive an already running server (no spawn)
  --pid=N            sample this server PID instead of the spawned one
  --match-timeout=S  flag a started match still running after this long (default 600)
  --finish-after=K   end a stage early once K more matches have finished (0 = off)
  --trace            record every match_state frame summary in the JSONL
  --verbose          print per-match errors on stderr
  --help             this text`;

function parseArgs(argv) {
    const flags = { stages: [], matches: 1, seats: 4, warm: 20, hold: 60, seed: 7, finishAfter: 0, matchTimeout: 600 };
    for (let i = 0; i < argv.length; i++) {
        const arg = argv[i];
        if (arg === "--help" || arg === "-h") {
            flags.help = true;
            continue;
        }
        if (arg === "--dry-run") {
            flags.dryRun = true;
            continue;
        }
        if (arg === "--verbose") {
            flags.verbose = true;
            continue;
        }
        if (arg === "--trace") {
            flags.trace = true;
            continue;
        }
        const match = /^--([a-z-]+)(?:=(.*))?$/.exec(arg);
        if (match === null) throw new Error(`unknown argument: ${arg}`);
        const [, name, inline] = match;
        const value = inline ?? argv[++i];
        if (value === undefined) throw new Error(`--${name} needs a value`);
        switch (name) {
            case "matches":
                flags.matches = Number(value);
                break;
            case "seats":
                flags.seats = Number(value);
                break;
            case "warm":
                flags.warm = Number(value);
                break;
            case "hold":
                flags.hold = Number(value);
                break;
            case "seed":
                flags.seed = Number(value);
                break;
            case "json":
                flags.json = value;
                break;
            case "stages":
                flags.stages = value.split(",").map(Number).filter((n) => n > 0);
                break;
            case "base-url":
                flags.baseUrl = value;
                break;
            case "pid":
                flags.pid = Number(value);
                break;
            case "match-timeout":
                flags.matchTimeout = Number(value);
                break;
            case "finish-after":
                flags.finishAfter = Number(value);
                break;
            default:
                throw new Error(`unknown option: --${name}`);
        }
    }
    if (!Number.isInteger(flags.matches) || flags.matches < 1) {
        throw new Error("--matches must be a positive integer");
    }
    if (!Number.isInteger(flags.seats) || flags.seats < 2 || flags.seats > 16) {
        throw new Error("--seats must be 2..16 (LobbyMemberCap)");
    }
    if (flags.stages.length > 0) {
        flags.stages = [...new Set(flags.stages)].sort((a, b) => a - b);
    }
    return flags;
}

// ---------------------------------------------------------------------------
// Server guards, mirrored from the code so the report names them
// ---------------------------------------------------------------------------

const GUARDS = {
    authBurst: 10, // RATE_AUTH_BURST: POST /auth/guest tokens per IP
    authRps: 0.5, // RATE_AUTH_RPS
    wsBurst: 30, // RATE_WS_BURST: WS action tokens per IP
    wsRps: 15, // RATE_WS_RPS
    maxConnPerIp: Number(process.env.MAX_CONN_PER_IP ?? 10), // MAX_CONN_PER_IP
    maxLobbies: Number(process.env.MAX_LOBBIES ?? 200), // MAX_LOBBIES
};

// Stay under the server's WS bucket: the same IP shares it across sockets.
const PACED_WS_RPS = GUARDS.wsRps - 1;
const PACED_WS_BURST = GUARDS.wsBurst - 2;

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

const now = () => performance.now();
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
const round1 = (n) => Math.round(n * 10) / 10;
const round2 = (n) => Math.round(n * 100) / 100;

function stderrLine(text) {
    process.stderr.write(`${text}\n`);
}

/** One in-memory JSONL sink, flushed at the end and on demand. */
class Recorder {
    constructor(file) {
        this.file = file;
        this.lines = [];
        if (file !== undefined) {
            fs.mkdirSync(path.dirname(path.resolve(file)), { recursive: true });
            fs.writeFileSync(file, "");
        }
    }

    write(record) {
        const line = JSON.stringify({ t_ms: Math.round(now()), ...record });
        this.lines.push(line);
        if (this.file !== undefined) fs.appendFileSync(this.file, `${line}\n`);
    }
}

/**
 * Token bucket shared by every client of one IP, shaped like the server's
 * RateLimiter: capacity tokens, `rate` tokens per second, first come first
 * served.
 */
class TokenBucket {
    constructor(capacity, rate, label) {
        this.capacity = capacity;
        this.rate = rate;
        this.label = label;
        this.tokens = capacity;
        this.updated = now();
        this.chain = Promise.resolve();
        this.waits = 0;
        this.totalWaitMs = 0;
    }

    refill() {
        const t = now();
        const elapsed = (t - this.updated) / 1000;
        this.tokens = Math.min(this.capacity, this.tokens + elapsed * this.rate);
        this.updated = t;
    }

    async take() {
        const run = this.chain.then(() => this.takeLocked());
        this.chain = run.catch(() => {});
        return run;
    }

    async takeLocked() {
        this.refill();
        if (this.tokens >= 1) {
            this.tokens -= 1;
            return 0;
        }
        const need = (1 - this.tokens) / this.rate;
        await sleep(Math.ceil(need * 1000));
        this.refill();
        this.tokens = Math.max(0, this.tokens - 1);
        this.waits += 1;
        this.totalWaitMs += need * 1000;
        return need * 1000;
    }
}

// ---------------------------------------------------------------------------
// A minimal RFC 6455 client over TLS: the server authenticates the WebSocket
// upgrade with a cookie header, and Node's built-in WebSocket cannot set one.
// ---------------------------------------------------------------------------

class WsClient {
    constructor(socket, onFrame) {
        this.socket = socket;
        this.onFrame = onFrame;
        this.buffer = Buffer.alloc(0);
        this.onError = undefined;
        this.fragments = [];
        this.fragmentOpcode = 0;
        this.closed = false;
        socket.on("data", (chunk) => this.onData(chunk));
        socket.on("error", () => {});
        socket.on("close", () => {
            this.closed = true;
        });
    }

    onData(chunk) {
        this.buffer = this.buffer.length === 0 ? chunk : Buffer.concat([this.buffer, chunk]);
        for (;;) {
            const frame = this.readFrame();
            if (frame === null) return;
            this.handleFrame(frame);
        }
    }

    readFrame() {
        const buf = this.buffer;
        if (buf.length < 2) return null;
        const fin = (buf[0] & 0x80) !== 0;
        const opcode = buf[0] & 0x0f;
        const masked = (buf[1] & 0x80) !== 0;
        let length = buf[1] & 0x7f;
        let offset = 2;
        if (length === 126) {
            if (buf.length < 4) return null;
            length = buf.readUInt16BE(2);
            offset = 4;
        } else if (length === 127) {
            if (buf.length < 10) return null;
            length = Number(buf.readBigUInt64BE(2));
            offset = 10;
        }
        if (masked) offset += 4;
        if (buf.length < offset + length) return null;
        let payload = buf.subarray(offset, offset + length);
        if (masked) {
            const mask = buf.subarray(offset - 4, offset);
            const copy = Buffer.allocUnsafe(length);
            for (let i = 0; i < length; i++) copy[i] = payload[i] ^ mask[i & 3];
            payload = copy;
        }
        this.buffer = buf.subarray(offset + length);
        return { fin, opcode, payload, wireBytes: offset + length };
    }

    handleFrame(frame) {
        const { fin, opcode, payload, wireBytes } = frame;
        if (opcode === 0x9) {
            this.writeFrame(0xa, payload);
            return;
        }
        if (opcode === 0xa) return;
        if (opcode === 0x8) {
            this.closed = true;
            this.socket.end();
            return;
        }
        if (opcode === 0x0) {
            this.fragments.push(payload);
            if (!fin) return;
            const text = Buffer.concat(this.fragments).toString("utf8");
            this.fragments = [];
            this.deliver(text, wireBytes);
            return;
        }
        if (!fin) {
            this.fragmentOpcode = opcode;
            this.fragments = [payload];
            return;
        }
        if (opcode === 0x1) this.deliver(payload.toString("utf8"), wireBytes);
    }

    writeFrame(opcode, payload) {
        if (this.closed) return;
        const mask = crypto.randomBytes(4);
        const length = payload.length;
        let header;
        if (length < 126) {
            header = Buffer.allocUnsafe(6);
            header[1] = 0x80 | length;
        } else if (length < 65536) {
            header = Buffer.allocUnsafe(8);
            header[1] = 0x80 | 126;
            header.writeUInt16BE(length, 2);
        } else {
            header = Buffer.allocUnsafe(14);
            header[1] = 0x80 | 127;
            header.writeBigUInt64BE(BigInt(length), 2);
        }
        header[0] = 0x80 | opcode;
        mask.copy(header, header.length - 4);
        const body = Buffer.allocUnsafe(length);
        for (let i = 0; i < length; i++) body[i] = payload[i] ^ mask[i & 3];
        this.socket.write(Buffer.concat([header, body]));
    }

    sendText(text) {
        this.writeFrame(0x1, Buffer.from(text, "utf8"));
    }

    deliver(text, wireBytes) {
        Promise.resolve(this.onFrame(text, wireBytes)).catch((error) => {
            if (this.onError !== undefined) this.onError(error);
        });
    }

    close() {
        if (this.closed) return;
        try {
            this.writeFrame(0x8, Buffer.alloc(0));
        } catch {
            // a socket already torn down by the peer needs no close frame
        }
        this.closed = true;
        this.socket.end();
    }
}

/**
 * Opens one WebSocket: TCP/TLS connect, HTTP upgrade with the guest cookie,
 * then frame reads. Resolves with the client or rejects with a tagged error so
 * the caller can tell a guard from a plain failure.
 */
function openSocket({ host, port, token, onFrame, onError, timeoutMs = 15000 }) {
    return new Promise((resolve, reject) => {
        const key = crypto.randomBytes(16).toString("base64");
        const socket = tls.connect(
            { host, port, rejectUnauthorized: false, servername: host },
            () => {
                const request = [
                    "GET / HTTP/1.1",
                    `Host: ${host}:${port}`,
                    "Upgrade: websocket",
                    "Connection: Upgrade",
                    `Sec-WebSocket-Key: ${key}`,
                    "Sec-WebSocket-Version: 13",
                    `Cookie: ws_token=${token}`,
                    "",
                    "",
                ].join("\r\n");
                socket.write(request);
            },
        );
        socket.setNoDelay(true);
        let head = Buffer.alloc(0);
        let settled = false;
        const timer = setTimeout(() => fail(new Error("ws upgrade timeout")), timeoutMs);

        const fail = (error) => {
            if (settled) return;
            settled = true;
            clearTimeout(timer);
            socket.removeAllListeners("data");
            socket.destroy();
            reject(error);
        };

        const onHead = (chunk) => {
            head = Buffer.concat([head, chunk]);
            const split = head.indexOf("\r\n\r\n");
            if (split < 0) return;
            const statusLine = head.subarray(0, head.indexOf("\r\n")).toString("latin1");
            const status = Number(statusLine.split(" ")[1]);
            if (status !== 101) {
                const error = new Error(`ws upgrade refused: ${statusLine}`);
                error.tag = status === 429 ? "conn_cap" : `http_${status}`;
                fail(error);
                return;
            }
            settled = true;
            clearTimeout(timer);
            socket.removeAllListeners("data");
            const rest = head.subarray(split + 4);
            const client = new WsClient(socket, onFrame);
            client.onError = onError;
            if (rest.length > 0) client.onData(rest);
            resolve(client);
        };

        socket.once("data", onHead);
        socket.on("error", (error) => fail(error));
    });
}

// ---------------------------------------------------------------------------
// Server process: own port, temp DB, own log, own PID
// ---------------------------------------------------------------------------

function freePort() {
    return new Promise((resolve, reject) => {
        const probe = net.createServer();
        probe.on("error", reject);
        probe.listen(0, "127.0.0.1", () => {
            const { port } = probe.address();
            probe.close(() => resolve(port));
        });
    });
}

function repoRoot() {
    return path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../..");
}

/**
 * Starts the worktree's own `uni_server` from a scratch folder: no `.env`, a
 * temp DB, a free port, and symlinks to the repo data the server reads. The
 * owner's server (port 9999) is never touched.
 */
async function startServer() {
    const root = repoRoot();
    const binary = process.env.UNI_SERVER_BIN ?? path.join(root, "build/Release/uni_server");
    if (!fs.existsSync(binary)) {
        throw new Error(`uni_server not built at ${binary} (see tests/load/README.md)`);
    }
    const port = await freePort();
    const scratch = fs.mkdtempSync(path.join(os.tmpdir(), "uni-load-"));
    for (const name of ["avatar", "mods", "public", "scenes", "contract"]) {
        const target = path.join(root, name);
        if (fs.existsSync(target)) fs.symlinkSync(target, path.join(scratch, name));
    }
    const logPath = path.join(scratch, "server.log");
    const logFd = fs.openSync(logPath, "a");
    const env = {
        ...process.env,
        PORT: String(port),
        DB_PATH: path.join(scratch, "load.sqlite"),
        SSL_CERT_PATH: path.join(root, "cert.pem"),
        SSL_KEY_PATH: path.join(root, "key.pem"),
        FRONTEND_PATH: path.join(root, "public"),
        UNI_MODS_DIR: path.join(root, "mods"),
        UNI_AVATAR_CATALOGUE: path.join(root, "avatar/catalogue"),
        EMAIL_MODE: "dev",
        JWT_SECRET: crypto.randomBytes(32).toString("hex"),
        PASSWORD_PEPPER: crypto.randomBytes(16).toString("hex"),
        CHAT_DM_KEY: crypto.randomBytes(32).toString("base64"),
        LOG_LEVEL: process.env.LOG_LEVEL ?? "info",
    };
    // stdbuf makes the server's stdout line-buffered, so the log is readable
    // while it runs; without it the C library blocks at 4 KB.
    const hasStdbuf = fs.existsSync("/usr/bin/stdbuf") || fs.existsSync("/bin/stdbuf");
    const command = hasStdbuf ? "stdbuf" : binary;
    const args = hasStdbuf ? ["-oL", "-eL", binary] : [];
    const child = spawn(command, args, {
        cwd: scratch,
        env,
        detached: true,
        stdio: ["ignore", logFd, logFd],
    });
    child.unref();
    fs.closeSync(logFd);

    const fail = (message) => {
        try {
            process.kill(child.pid, "SIGKILL");
        } catch {
            // the process already exited
        }
        throw new Error(message);
    };

    const deadline = now() + 60000;
    for (;;) {
        if (child.exitCode !== null) {
            fail(`uni_server exited ${child.exitCode}\n${readTail(logPath, 20)}`);
        }
        const up = await new Promise((resolve) => {
            const probe = tls.connect(
                { host: "127.0.0.1", port, rejectUnauthorized: false },
                () => {
                    probe.destroy();
                    resolve(true);
                },
            );
            probe.on("error", () => resolve(false));
            probe.setTimeout(1000, () => {
                probe.destroy();
                resolve(false);
            });
        });
        if (up) break;
        if (now() > deadline) {
            fail(`uni_server did not listen within 60 s\n${readTail(logPath, 20)}`);
        }
        await sleep(250);
    }
    return { url: `https://127.0.0.1:${port}`, port, pid: child.pid, logPath, scratch, child };
}

function readTail(file, lines) {
    try {
        return fs.readFileSync(file, "utf8").trimEnd().split("\n").slice(-lines).join("\n");
    } catch {
        return "";
    }
}

function stopServer(server) {
    if (server === null) return;
    try {
        process.kill(server.pid, "SIGTERM");
    } catch {
        return;
    }
    const deadline = now() + 5000;
    while (now() < deadline) {
        try {
            process.kill(server.pid, 0);
        } catch {
            return;
        }
        Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 100);
    }
    try {
        process.kill(server.pid, "SIGKILL");
    } catch {
        // already gone
    }
}

// ---------------------------------------------------------------------------
// /proc sampling: RSS and CPU of the server, 1 Hz
// ---------------------------------------------------------------------------

const CLK_TCK = (() => {
    try {
        return Number(execFileSync("getconf", ["CLK_TCK"], { encoding: "utf8" }).trim()) || 100;
    } catch {
        return 100;
    }
})();

function readProcSample(pid) {
    try {
        const status = fs.readFileSync(`/proc/${pid}/status`, "utf8");
        const stat = fs.readFileSync(`/proc/${pid}/stat`, "utf8");
        const rss = /^VmRSS:\s+(\d+) kB/m.exec(status);
        const hwm = /^VmHWM:\s+(\d+) kB/m.exec(status);
        const threads = /^Threads:\s+(\d+)/m.exec(status);
        const fields = stat.slice(stat.lastIndexOf(")") + 2).split(" ");
        return {
            rssKb: rss === null ? 0 : Number(rss[1]),
            hwmKb: hwm === null ? 0 : Number(hwm[1]),
            threads: threads === null ? 0 : Number(threads[1]),
            cpuTicks: Number(fields[11]) + Number(fields[12]),
        };
    } catch {
        return null;
    }
}

function logMetricState(logPath) {
    const text = readTailAll(logPath);
    return {
        tickMetric: /uni_match_tick_us/.test(text),
        lagMetric: /uni_loop_lag_ms/.test(text),
        stallWarn: (text.match(/\[WARN\s*\] \[DbWorker\]/g) ?? []).length,
        errorLines: (text.match(/\[ERROR\]/g) ?? []).length,
        warnLines: (text.match(/\[WARN\s*\]/g) ?? []).length,
    };
}

function readTailAll(logPath) {
    try {
        const stat = fs.statSync(logPath);
        const from = Math.max(0, stat.size - 4 * 1024 * 1024);
        const fd = fs.openSync(logPath, "r");
        const buffer = Buffer.alloc(stat.size - from);
        fs.readSync(fd, buffer, 0, buffer.length, from);
        fs.closeSync(fd);
        return buffer.toString("utf8");
    } catch {
        return "";
    }
}

// ---------------------------------------------------------------------------
// [Metrics] window lines, from `UNI_TICK_METRICS=1`
// ---------------------------------------------------------------------------

// Fixed edges from `TickMetrics`/`BucketHistogram` (`tick_metrics.cpp`): the
// counts are per bucket, one value lands in the first bucket whose edge holds
// it, and `${edges.at(-1)}..max` is the overflow bucket. The percentile is an
// estimate inside the bucket that holds the rank, so it is only as sharp as
// the edge spacing; `bound` is the conservative bucket upper edge.
const TICK_EDGES_US = [50, 100, 250, 500, 1000, 2500, 5000, 10000, 25000, 50000];
const LAG_EDGES_MS = [1, 2, 5, 10, 20, 50, 100];

function stripAnsi(text) {
    return text.replace(/\x1b\[[0-9;]*m/g, "");
}

function msOfDay(date) {
    return (
        date.getHours() * 3600000 +
        date.getMinutes() * 60000 +
        date.getSeconds() * 1000 +
        date.getMilliseconds()
    );
}

function histogramField(body, name) {
    const at = body.indexOf(`${name}{`);
    if (at < 0) return null;
    const start = at + name.length + 1;
    const end = body.indexOf("}", start);
    if (end < 0) return null;
    return body.slice(start, end);
}

function parseHistogram(text, edges) {
    const n = Number(/n=(\d+)/.exec(text)?.[1] ?? 0);
    const counts = edges.map((edge) => Number(new RegExp(` le${edge}=(\\d+)`).exec(text)?.[1] ?? 0));
    const overflow = Number(/ le\+Inf=(\d+)/.exec(text)?.[1] ?? 0);
    const max = Number(/ max=(\d+)/.exec(text)?.[1] ?? 0);
    return { n, counts: [...counts, overflow], max };
}

function parseMetricsWindow(line) {
    const plain = stripAnsi(line);
    const window = /\[Metrics\] window=(\d+)s (.*)$/.exec(plain);
    if (window === null) return null;
    const stamp = /\[(\d{2}):(\d{2}):(\d{2})\.(\d{3})\]/.exec(plain);
    const body = window[2];
    const tickText = histogramField(body, "uni_match_tick_us");
    const botText = histogramField(body, "uni_bot_turn_us");
    const lagText = histogramField(body, "uni_loop_lag_ms");
    const sendsText = histogramField(body, "sends");
    if (tickText === null) return null;
    const send = (name) => Number(new RegExp(`${name}=(\\d+)`).exec(sendsText ?? "")?.[1] ?? 0);
    return {
        at_ms:
            stamp === null
                ? null
                : Number(stamp[1]) * 3600000 + Number(stamp[2]) * 60000 + Number(stamp[3]) * 1000 + Number(stamp[4]),
        window_s: Number(window[1]),
        tick: parseHistogram(tickText, TICK_EDGES_US),
        bot_turn: botText === null ? null : parseHistogram(botText, TICK_EDGES_US),
        lag: lagText === null ? null : parseHistogram(lagText, LAG_EDGES_MS),
        sends:
            sendsText === null
                ? null
                : {
                      ok: send("ok"),
                      backpressure: send("backpressure"),
                      dropped: send("dropped"),
                      max_buffered: send("max_buffered"),
                      bytes: send("bytes"),
                  },
    };
}

/** Pooled histogram over windows: sum the per-bucket counts, keep the max. */
function poolHistogram(histograms) {
    const present = histograms.filter((histogram) => histogram !== null && histogram.n > 0);
    if (present.length === 0) return null;
    return {
        n: present.reduce((sum, histogram) => sum + histogram.n, 0),
        counts: present[0].counts.map((_, bucket) =>
            present.reduce((sum, histogram) => sum + (histogram.counts[bucket] ?? 0), 0),
        ),
        max: Math.max(...present.map((histogram) => histogram.max)),
    };
}

function quantile(histogram, edges, percent) {
    const rank = (percent / 100) * histogram.n;
    let bucket = 0;
    let before = 0;
    let cumulative = 0;
    for (; bucket < histogram.counts.length; bucket++) {
        cumulative += histogram.counts[bucket];
        if (cumulative >= rank) break;
        before = cumulative;
    }
    if (bucket >= histogram.counts.length) bucket = histogram.counts.length - 1;
    const inBucket = cumulative - before;
    const lower = bucket === 0 ? 0 : edges[bucket - 1];
    const upper = bucket < edges.length ? edges[bucket] : Math.max(lower, histogram.max);
    const fraction = inBucket === 0 ? 1 : (rank - before) / inBucket;
    const inside = lower + (upper - lower) * Math.min(1, Math.max(0, fraction));
    // The bucket edge bounds the rank, `max` bounds the sample: a linear guess
    // inside the top bucket can overshoot the largest real value.
    return {
        value: round1(Math.min(histogram.max, Math.max(lower, inside))),
        bound: upper,
    };
}

function summariseHistogram(histogram, edges) {
    if (histogram === null) return null;
    const p50 = quantile(histogram, edges, 50);
    const p99 = quantile(histogram, edges, 99);
    return {
        n: histogram.n,
        p50: p50.value,
        p50_bound: p50.bound,
        p99: p99.value,
        p99_bound: p99.bound,
        max: histogram.max,
    };
}

/**
 * Reads the windows the server logged during `[from, to]` (wall clock, both
 * `Date`). The window line covers the previous `window_s`; the count that
 * straddles the hold start is kept, the error is under one window.
 */
function readStageMetrics(logPath, from, to) {
    const empty = {
        available: false,
        windows: 0,
        window_s: null,
        bucket_edges_us: TICK_EDGES_US,
        bucket_edges_ms: LAG_EDGES_MS,
        tick: null,
        bot_turn: null,
        lag: null,
        sends: null,
        stall_warn: 0,
    };
    if (logPath === null) return empty;
    let text;
    try {
        text = fs.readFileSync(logPath, "utf8");
    } catch {
        return empty;
    }
    const fromMs = msOfDay(from);
    const toMs = msOfDay(to) < fromMs ? msOfDay(to) + 86400000 : msOfDay(to);
    const inside = (at) => at !== null && at >= fromMs && at <= toMs;
    const windows = [];
    let stallWarn = 0;
    for (const line of text.split("\n")) {
        const plain = stripAnsi(line);
        const window = parseMetricsWindow(line);
        if (window !== null) {
            if (inside(window.at_ms)) windows.push(window);
            continue;
        }
        if (!/\[WARN\s*\] \[DbWorker\]/.test(plain)) continue;
        const stamp = /\[(\d{2}):(\d{2}):(\d{2})\.(\d{3})\]/.exec(plain);
        if (stamp === null) continue;
        const at = Number(stamp[1]) * 3600000 + Number(stamp[2]) * 60000 + Number(stamp[3]) * 1000 + Number(stamp[4]);
        if (inside(at)) stallWarn += 1;
    }
    if (windows.length === 0) return { ...empty, stall_warn: stallWarn };
    const pool = (key) => poolHistogram(windows.map((window) => window[key]));
    const sums = windows.reduce(
        (total, window) => {
            if (window.sends === null) return total;
            total.ok += window.sends.ok;
            total.backpressure += window.sends.backpressure;
            total.dropped += window.sends.dropped;
            total.max_buffered = Math.max(total.max_buffered, window.sends.max_buffered);
            total.bytes += window.sends.bytes;
            return total;
        },
        { ok: 0, backpressure: 0, dropped: 0, max_buffered: 0, bytes: 0 },
    );
    return {
        available: true,
        windows: windows.length,
        window_s: windows[0].window_s,
        bucket_edges_us: TICK_EDGES_US,
        bucket_edges_ms: LAG_EDGES_MS,
        tick: summariseHistogram(pool("tick"), TICK_EDGES_US),
        bot_turn: summariseHistogram(pool("bot_turn"), TICK_EDGES_US),
        lag: summariseHistogram(pool("lag"), LAG_EDGES_MS),
        sends: sums,
        stall_warn: stallWarn,
    };
}

// ---------------------------------------------------------------------------
// One match: guest -> socket -> lobby -> bots -> start -> watch -> restart
// ---------------------------------------------------------------------------

function readerHand(state, username) {
    const seats = Array.isArray(state.players) ? state.players : [];
    const seat = seats.find(
        (player) => player.username === username || player.name === username,
    );
    if (seat === undefined || !Array.isArray(seat.hand)) return null;
    return seat.hand.length;
}

class MatchWorker {
    constructor({ index, flags, run, rec, clients }) {
        this.index = index;
        this.flags = flags;
        this.run = run;
        this.rec = rec;
        this.clients = clients;
        this.name = `load${flags.seed}m${index}`;
        this.username = null;
        this.token = null;
        this.socket = null;
        this.inMatch = false;
        this.finished = 0;
        this.restarts = 0;
        this.startAttempts = 0;
        this.errors = [];
        this.frames = 0;
        this.bytes = 0;
        this.lastFrameAt = 0;
        this.maxGapMs = 0;
        this.gapSumMs = 0;
        this.gapCount = 0;
        this.lastActKey = "";
        this.lastParkKey = "";
        this.lastActAt = Number.NEGATIVE_INFINITY;
        this.respondedWindows = new Set();
        this.readiedForKey = -1;
        this.dead = false;
        this.matchStartedAt = 0;
        this.lobbyJoined = false;
        this.botsFilled = false;
        this.botCount = 0;
        this.myTurns = 0;
        this.keeps = 0;
        this.passes = 0;
    }

    async waitUntil(predicate, timeoutMs) {
        const deadline = now() + timeoutMs;
        while (now() < deadline) {
            if (predicate()) return true;
            await sleep(25);
        }
        return false;
    }

    guard(kind, detail) {
        this.run.guards.push({
            kind,
            match: this.index + 1,
            matches: this.run.active,
            seats: this.flags.seats,
            detail,
        });
        this.rec.write({
            type: "guard",
            guard: kind,
            match_index: this.index + 1,
            active_matches: this.run.active,
            seats: this.flags.seats,
            detail,
        });
        stderrLine(
            `guard: ${kind} at match ${this.index + 1} (${this.run.active} active, ` +
                `${this.flags.seats} seats) — ${detail}`,
        );
    }

    fail(stage, detail) {
        this.errors.push({ stage, detail });
        this.rec.write({
            type: "error",
            stage,
            detail,
            match_index: this.index + 1,
        });
        if (this.flags.verbose) stderrLine(`match ${this.index + 1} ${stage}: ${detail}`);
    }

    async authenticate() {
        for (let attempt = 0; attempt < 30; attempt++) {
            await this.run.authBucket.take();
            const res = await fetch(`${this.run.url}/auth/guest`, {
                method: "POST",
                headers: { "content-length": "0" },
            });
            if (res.status === 200) {
                const body = await res.json();
                if (typeof body.username === "string" && body.username.length > 0) {
                    this.username = body.username;
                }
                const cookies = res.headers.getSetCookie();
                for (const cookie of cookies) {
                    const match = /ws_token=([^;]+)/.exec(cookie);
                    if (match !== null) {
                        this.token = match[1];
                        return;
                    }
                }
                throw new Error("guest auth set no ws_token cookie");
            }
            if (res.status === 429) {
                this.guard(
                    "auth_bucket",
                    "POST /auth/guest 429 — per-IP burst 10, refill 0.5/s (RATE_AUTH_BURST/RATE_AUTH_RPS)",
                );
                await sleep(2000 * (attempt + 1));
                continue;
            }
            throw new Error(`guest auth failed: ${res.status}`);
        }
        throw new Error("guest auth never left the auth bucket");
    }

    async connect() {
        for (let attempt = 0; attempt < 5; attempt++) {
            try {
                this.socket = await openSocket({
                    host: this.run.host,
                    port: this.run.port,
                    token: this.token,
                    onFrame: (text, bytes) => this.onFrame(text, bytes),
                    onError: (error) => this.fail("frame", String(error?.stack ?? error)),
                });
                return;
            } catch (error) {
                if (error.tag === "conn_cap") {
                    this.guard(
                        "max_conn_per_ip",
                        `WS upgrade 429 — MAX_CONN_PER_IP=${GUARDS.maxConnPerIp} for this IP`,
                    );
                    this.dead = true;
                    return;
                }
                if (attempt === 4) throw error;
                await sleep(500 * (attempt + 1));
            }
        }
    }

    async send(action, extra = {}) {
        if (this.socket === null || this.socket.closed) return;
        await this.run.wsBucket.take();
        this.socket.sendText(JSON.stringify({ action, request_id: `${action}-${this.index}` , ...extra }));
    }

    async startMatch() {
        this.startAttempts += 1;
        this.pendingStart = true;
        await this.send("lobby_start_match");
    }

    async onFrame(text, wireBytes) {
        const at = now();
        this.frames += 1;
        this.bytes += wireBytes;
        this.run.frames += 1;
        this.run.bytes += wireBytes;
        if (this.lastFrameAt !== 0) {
            const gap = at - this.lastFrameAt;
            if (gap > this.maxGapMs) this.maxGapMs = gap;
            this.gapSumMs += gap;
            this.gapCount += 1;
            if (gap > this.run.maxGapMs) this.run.maxGapMs = gap;
        }
        this.lastFrameAt = at;

        if (text.length > 512 * 1024) return;
        let msg;
        try {
            msg = JSON.parse(text);
        } catch {
            if (this.flags.trace) {
                this.rec.write({ type: "frame_unparsed", match_index: this.index + 1, head: text.slice(0, 160) });
            }
            return;
        }
        const action = msg.action;
        if (this.flags.trace && this.frames < 200) {
            this.rec.write({ type: "frame", match_index: this.index + 1, action: action ?? null, id: msg.id ?? null, len: text.length });
        }

        if (action === "lobby_joined" || action === "lobby_updated") {
            this.lobbyJoined = true;
            const lobby = msg.lobby;
            const seen = lobby?.settings?.bot_count;
            if (typeof seen === "number" && seen > this.botCount) {
                this.botCount = seen;
                if (seen >= this.flags.seats - 1) this.botsFilled = true;
            }
            const me = Array.isArray(lobby?.members)
                ? lobby.members.find((member) => member.username === this.username)
                : undefined;
            if (me !== undefined && me.is_ready === true) this.readySeen = true;
            return;
        }

        if (action === "match_event") {
            const id = msg.id;
            if (id === "players_ready") {
                if (this.readiedForKey !== this.startAttempts) {
                    this.readiedForKey = this.startAttempts;
                    await this.send("match_client_ready");
                }
                return;
            }
            if (id === "match_begin") {
                this.inMatch = true;
                this.matchStartedAt = at;
                return;
            }
            return;
        }

        if (action === "match_over") {
            this.inMatch = false;
            this.finished += 1;
            this.run.finished += 1;
            this.rec.write({
                type: "match_end",
                match_index: this.index + 1,
                match_number: this.finished,
                duration_ms: Math.round(at - this.matchStartedAt),
                frames: this.frames,
                bytes: this.bytes,
            });
            await sleep(1000);
            this.restarts += 1;
            await this.startMatch();
            return;
        }

        if (action === "match_state_updated") {
            if (this.flags.trace) {
                const state = msg.match_state ?? {};
                this.rec.write({
                    type: "trace",
                    match_index: this.index + 1,
                    action,
                    current_player: state.current_player ?? null,
                    me: this.username,
                    round: state.round ?? null,
                    pending: state.pending_play_drawn ?? null,
                    window: state.window == null ? null : (state.window.window_id ?? true),
                    prompts: Array.isArray(state.prompts) ? state.prompts.length : 0,
                    hand: readerHand(state, this.username),
                    draw_pile: state.draw_pile?.count ?? null,
                    seq: state.seq_watermark ?? null,
                    deadline_ms: state.turn_deadline_ms ?? null,
                });
            }
            await this.playDrawOnly(msg.match_state, at);
            return;
        }

        if (action === "error") {
            const code = msg.code;
            if (code === "rate_limited") {
                this.guard(
                    "ws_action_bucket",
                    "WS action 429/rate_limited — per-IP burst 30, refill 15/s (RATE_WS_BURST/RATE_WS_RPS)",
                );
                return;
            }
            if (code === "match_already_started") {
                await sleep(750);
                await this.startMatch();
                return;
            }
            if (code === "not_enough_ready") {
                // The host stays ready across rematches; a refusal here is the
                // teardown race after match_over, so retry the start alone.
                this.readyRetries = (this.readyRetries ?? 0) + 1;
                if (this.readyRetries <= 4) {
                    await sleep(750);
                    await this.startMatch();
                }
                return;
            }
            if (code === "internal_error" && this.run.lobbiesCreated >= GUARDS.maxLobbies) {
                this.guard("max_lobbies", `lobby_create refused with MAX_LOBBIES=${GUARDS.maxLobbies}`);
                this.dead = true;
                return;
            }
            this.fail(action, `${code}${msg.detail === undefined ? "" : ` ${msg.detail}`}`);
            return;
        }
    }

    /**
     * R2: the host seat draws and passes only. A voluntary draw that parks a
     * play/keep choice is resolved with match_keep_drawn; a response window is
     * declined with `pass`. No card is ever chosen.
     */
    async playDrawOnly(state, at) {
        if (state === undefined || state === null) return;
        const mine = this.username !== null && state.current_player === this.username;

        const parked = state.pending_play_drawn;
        if (parked != null && parked.player === this.username) {
            // A park resolves itself on keep, so one send per parked card is
            // enough: the clock throttle would drop the only timely frame.
            const key = `keep:${parked.card ?? "?"}:${state.seq_watermark}`;
            if (key === this.lastParkKey) return;
            this.lastParkKey = key;
            this.lastActAt = at;
            this.keeps += 1;
            await this.send("match_keep_drawn");
            return;
        }

        const window = state.window;
        if (window != null && Array.isArray(window.targets)) {
            const id = window.window_id;
            if (window.targets.includes(this.username) && !this.respondedWindows.has(id)) {
                this.respondedWindows.add(id);
                if (this.respondedWindows.size > 500) this.respondedWindows.clear();
                this.passes += 1;
                await this.send("match_window_response", { window_id: id, pass: true });
                return;
            }
        }

        if (!mine) return;
        if (at - this.lastActAt < 900) return;
        const key = `${state.round}:${state.current_player}:${state.seq_watermark}`;
        if (key === this.lastActKey) return;
        this.lastActKey = key;
        this.lastActAt = at;
        this.myTurns += 1;
        await this.send("match_draw_card");
    }

    async build() {
        await this.authenticate();
        await this.connect();
        if (this.dead) return;
        const botCount = this.flags.seats - 1;
        this.run.lobbiesCreated += 1;
        await this.send("lobby_create", { name: this.name, is_public: false });
        await this.waitUntil(() => this.lobbyJoined, 10000);
        await this.send("lobby_update_settings", {
            max_players: this.flags.seats,
            bot_count: botCount,
        });
        await this.waitUntil(() => this.botsFilled, 10000);
        await this.send("lobby_toggle_ready");
        await this.waitUntil(() => this.readySeen === true, 3000);
        await this.startMatch();
    }

    countersAtSample() {
        return { frames: this.frames, bytes: this.bytes };
    }

    close() {
        if (this.socket !== null) this.socket.close();
    }
}

// ---------------------------------------------------------------------------
// Plan and dry run
// ---------------------------------------------------------------------------

function authSchedule(count) {
    // Token bucket burst 10, refill 0.5/s: the first 10 guests are free, then
    // one every 2 s.
    const schedule = [];
    let tokens = GUARDS.authBurst;
    let clockMs = 0;
    for (let i = 0; i < count; i++) {
        if (tokens < 1) {
            clockMs += (1 / GUARDS.authRps) * 1000;
            tokens = Math.min(GUARDS.authBurst, tokens + 1);
        }
        tokens -= 1;
        schedule.push({ match: i + 1, at_ms: Math.round(clockMs) });
    }
    return schedule;
}

function printDryRun(flags) {
    const stages = flags.stages.length > 0 ? flags.stages : [flags.matches];
    const actsPerMatch = 5; // create, update_settings, toggle_ready, start, client_ready
    const out = [];
    out.push(`plan: seats=${flags.seats} stages=${stages.join(",")} warm=${flags.warm}s hold=${flags.hold}s seed=${flags.seed}`);
    out.push(
        `guard math: MAX_CONN_PER_IP=${GUARDS.maxConnPerIp} clients from one IP, ` +
            `MAX_LOBBIES=${GUARDS.maxLobbies}, auth burst=${GUARDS.authBurst} refill=${GUARDS.authRps}/s, ` +
            `ws burst=${GUARDS.wsBurst} refill=${GUARDS.wsRps}/s`,
    );
    out.push(
        `pacing: auth one guest each, burst ${GUARDS.authBurst} then 1 per ` +
            `${round1(1 / GUARDS.authRps)}s; ws actions ${PACED_WS_RPS}/s burst ${PACED_WS_BURST} shared by all sockets`,
    );
    out.push(
        `guards expected: one socket per match from one IP, so matches 1..${GUARDS.maxConnPerIp} pass and ` +
            `match ${GUARDS.maxConnPerIp + 1} is refused by MAX_CONN_PER_IP; ` +
            `stages above ${GUARDS.maxConnPerIp} need a second source IP or a higher guard`,
    );
    out.push(
        `server work per stage: bots only except one host socket per match; ` +
            `~${actsPerMatch} paced lobby actions per (re)start per match`,
    );
    out.push("");
    out.push("paced guest schedule (seconds from run start):");
    for (const stage of stages) {
        const schedule = authSchedule(stage);
        const buckets = [];
        for (const item of schedule) {
            const second = Math.floor(item.at_ms / 1000);
            const last = buckets[buckets.length - 1];
            if (last !== undefined && last.second === second) last.matches.push(item.match);
            else buckets.push({ second, matches: [item.match] });
        }
        out.push(`  stage ${stage} matches:`);
        for (const bucket of buckets) out.push(`    t=${bucket.second}s  match ${bucket.matches.join(",")}`);
    }
    out.push("");
    out.push("per-sample record: rss_kb, cpu_pct, frames/s, bytes/s, max_gap_ms, clients, matches, seats, guard counts");
    out.push("tick/bot/lag percentiles: from the server's [Metrics] windows when UNI_TICK_METRICS=1");
    process.stdout.write(`${out.join("\n")}\n`);
}

// ---------------------------------------------------------------------------
// Run
// ---------------------------------------------------------------------------

function newRun(flags, url, port) {
    const authBucket = new TokenBucket(GUARDS.authBurst, GUARDS.authRps, "auth");
    const wsBucket = new TokenBucket(PACED_WS_BURST, PACED_WS_RPS, "ws");
    return {
        url,
        port,
        host: "127.0.0.1",
        active: 0,
        workers: [],
        guards: [],
        frames: 0,
        bytes: 0,
        maxGapMs: 0,
        finished: 0,
        stalls: 0,
        lobbiesCreated: 0,
        samples: [],
        authBucket,
        wsBucket,
    };
}

async function runStage({ flags, run, rec, server, stageMatches, stageLabel, stageFinish = 0 }) {
    while (run.workers.length < stageMatches) {
        const index = run.workers.length;
        const worker = new MatchWorker({ index, flags, run, rec, clients: run.workers });
        run.workers.push(worker);
        try {
            await worker.build();
        } catch (error) {
            worker.fail("build", String(error.message ?? error));
        }
        if (!worker.dead) run.active += 1;
        if (run.guards.some((guard) => guard.kind === "max_conn_per_ip")) break;
        await sleep(50);
    }

    const warmUntil = now() + flags.warm * 1000;
    const holdStartWall = new Date(Date.now() + flags.warm * 1000);
    const holdUntil = warmUntil + flags.hold * 1000;
    const firstCpu = readProcSample(server.pid);
    let previous = firstCpu;
    let previousAt = now();
    let frameCursor = run.frames;
    let byteCursor = run.bytes;

    const sample = () => {
        const at = now();
        const dtS = (at - previousAt) / 1000;
        if (dtS < 0.25) return;
        const proc = readProcSample(server.pid);
        let cpuPct = 0;
        if (proc !== null && previous !== null && dtS > 0) {
            const ticks = proc.cpuTicks - previous.cpuTicks;
            cpuPct = (ticks / CLK_TCK / dtS) * 100;
        }
        previous = proc;
        previousAt = at;
        const frames = run.frames;
        const bytes = run.bytes;
        const framesPerS = dtS > 0 ? (frames - frameCursor) / dtS : 0;
        const bytesPerS = dtS > 0 ? (bytes - byteCursor) / dtS : 0;
        frameCursor = frames;
        byteCursor = bytes;
        const record = {
            type: "sample",
            stage: stageLabel,
            matches: run.workers.filter((worker) => !worker.dead).length,
            clients: run.workers.filter((worker) => !worker.dead && worker.socket !== null).length,
            seats: flags.seats,
            phase: at < warmUntil ? "warm" : "hold",
            rss_kb: proc === null ? 0 : proc.rssKb,
            rss_mb: proc === null ? 0 : round1(proc.rssKb / 1024),
            cpu_pct: round1(cpuPct),
            threads: proc === null ? 0 : proc.threads,
            frames,
            bytes,
            frames_per_s: round1(framesPerS),
            bytes_per_s: Math.round(bytesPerS),
            max_gap_ms: Math.round(run.maxGapMs),
            matches_finished: run.finished,
            stalls: run.stalls,
            guards: guardCounts(run.guards),
        };
        run.samples.push(record);
        rec.write(record);
    };

    const timer = setInterval(sample, 1000);
    sample();
    const finishTarget = stageFinish > 0 ? run.finished + stageFinish : 0;
    while (now() < holdUntil && (finishTarget === 0 || run.finished < finishTarget)) {
        for (const worker of run.workers) {
            if (!worker.inMatch || worker.matchStartedAt === 0) continue;
            if (worker.stallReported) continue;
            if (now() - worker.matchStartedAt <= flags.matchTimeout * 1000) continue;
            worker.stallReported = true;
            run.stalls += 1;
            rec.write({
                type: "stall",
                match_index: worker.index + 1,
                match_started_ms_ago: Math.round(now() - worker.matchStartedAt),
                detail: `a started match is older than --match-timeout=${flags.matchTimeout}s`,
            });
            if (flags.verbose) stderrLine(`match ${worker.index + 1}: stall watchdog fired`);
        }
        await sleep(Math.min(500, Math.max(50, holdUntil - now())));
    }
    clearInterval(timer);
    sample();

    const metrics = readStageMetrics(server.logPath ?? null, holdStartWall, new Date());
    return summariseStage(run, flags, stageLabel, firstCpu, metrics);
}

function guardCounts(guards) {
    const counts = {};
    for (const guard of guards) counts[guard.kind] = (counts[guard.kind] ?? 0) + 1;
    return counts;
}

function summariseStage(run, flags, stageLabel, firstCpu, metrics) {
    const hold = run.samples.filter((sample) => sample.phase === "hold");
    const pick = hold.length > 0 ? hold : run.samples;
    const peak = (field) => (pick.length === 0 ? 0 : Math.max(...pick.map((s) => s[field])));
    const evil = (field) => (pick.length === 0 ? 0 : Math.round(pick.reduce((a, s) => a + s[field], 0) / pick.length));
    const workers = run.workers;
    const frames = workers.reduce((a, w) => a + w.frames, 0);
    const bytes = workers.reduce((a, w) => a + w.bytes, 0);
    const errors = workers.reduce((a, w) => a + w.errors.length, 0);
    const dead = workers.filter((w) => w.dead).length;
    const sum = (field) => workers.reduce((a, w) => a + w[field], 0);
    return {
        type: "summary",
        stage: stageLabel,
        matches: workers.filter((worker) => !worker.dead).length,
        seats: flags.seats,
        warm_s: flags.warm,
        hold_s: flags.hold,
        host_draws: sum("myTurns"),
        host_keeps: sum("keeps"),
        host_passes: sum("passes"),
        restarts: sum("restarts"),
        rss_mb_peak: peak("rss_mb"),
        rss_mb_idle: run.baselineRssMb ?? null,
        cpu_pct_peak: peak("cpu_pct"),
        cpu_pct_avg: round1(evil("cpu_pct")),
        frames,
        bytes,
        frames_per_s_peak: peak("frames_per_s"),
        bytes_per_s_peak: peak("bytes_per_s"),
        frames_per_client: workers.length === 0 ? 0 : Math.round(frames / workers.length),
        max_gap_ms: Math.round(run.maxGapMs),
        matches_finished: run.finished,
        stalls: run.stalls,
        disconnects: dead,
        errors,
        guards: guardCounts(run.guards),
        first_limit: run.guards.length === 0 ? null : run.guards[0].kind,
        metrics,
        tick_p50_us: metrics.tick?.p50 ?? null,
        tick_p99_us: metrics.tick?.p99 ?? null,
        tick_p99_bound_us: metrics.tick?.p99_bound ?? null,
        tick_max_us: metrics.tick?.max ?? null,
        bot_turn_p50_us: metrics.bot_turn?.p50 ?? null,
        bot_turn_p99_us: metrics.bot_turn?.p99 ?? null,
        bot_turn_p99_bound_us: metrics.bot_turn?.p99_bound ?? null,
        bot_turn_max_us: metrics.bot_turn?.max ?? null,
        lag_p99_ms: metrics.lag?.p99 ?? null,
        lag_p99_bound_ms: metrics.lag?.p99_bound ?? null,
        lag_max_ms: metrics.lag?.max ?? null,
        stall_warn: metrics.stall_warn,
        tick_p99: metrics.tick === null ? "not available (no [Metrics] window in the hold)" : metrics.tick.p99,
        lag_p99: metrics.lag === null ? "not available (no [Metrics] window in the hold)" : metrics.lag.p99,
    };
}

function printTable(stageSummaries) {
    const lines = [];
    lines.push("");
    lines.push(
        "| stage | matches x seats | RSS MB | CPU % (avg/peak) | frames/s | frames/client | MB/client | max gap ms | finished | guards |",
    );
    lines.push("|---|---|---|---|---|---|---|---|---|---|");
    for (const summary of stageSummaries) {
        const guards = Object.entries(summary.guards)
            .map(([kind, count]) => `${kind}×${count}`)
            .join(",");
        lines.push(
            `| ${summary.stage} | ${summary.matches}x${summary.seats} | ${summary.rss_mb_peak} | ` +
                `${summary.cpu_pct_avg}/${summary.cpu_pct_peak} | ${summary.frames_per_s_peak} | ` +
                `${summary.frames_per_client} | ${round2(summary.bytes / 1048576 / Math.max(1, summary.matches))} | ` +
                `${summary.max_gap_ms} | ${summary.matches_finished} | ${guards === "" ? "-" : guards} |`,
        );
    }
    lines.push("");
    const metricRows = stageSummaries.filter((summary) => summary.metrics?.available);
    if (metricRows.length === 0) {
        lines.push("tick/lag percentiles: not available (no [Metrics] window in the hold; set UNI_TICK_METRICS=1)");
    } else {
        lines.push(
            `[Metrics] windows: ${metricRows[0].metrics.window_s} s each, pooled over each stage's hold; ` +
                `tick/bot edges µs [${TICK_EDGES_US.join(",")}], lag edges ms [${LAG_EDGES_MS.join(",")}]; ` +
                `p99(le) is the conservative bucket upper edge`,
        );
        lines.push("");
        lines.push(
            "| stage | windows | tick µs p50/p99(le)/max | bot µs p50/p99(le)/max | lag ms p99(le)/max | sends ok/bp/drop | max buffered | stall WARN |",
        );
        lines.push("|---|---|---|---|---|---|---|---|");
        for (const summary of metricRows) {
            const metrics = summary.metrics;
            const shape = (histogram) =>
                histogram === null
                    ? "-"
                    : `${histogram.p50} / ${histogram.p99}(le${histogram.p99_bound}) / ${histogram.max}`;
            lines.push(
                `| ${summary.stage} | ${metrics.windows} | ${shape(metrics.tick)} | ` +
                    `${shape(metrics.bot_turn)} | ${shape(metrics.lag)} | ` +
                    `${metrics.sends?.ok ?? 0}/${metrics.sends?.backpressure ?? 0}/${metrics.sends?.dropped ?? 0} | ` +
                    `${metrics.sends?.max_buffered ?? 0} | ${metrics.stall_warn} |`,
            );
        }
    }
    lines.push("");
    const guards = stageSummaries.flatMap((summary) => Object.keys(summary.guards));
    lines.push(
        guards.length === 0
            ? "guards: none fired"
            : `guards: ${[...new Set(guards)].join(", ")} — a guard is a server limit, not measured capacity`,
    );
    process.stdout.write(`${lines.join("\n")}\n`);
}

async function main() {
    const flags = parseArgs(process.argv.slice(2));
    if (flags.help) {
        process.stdout.write(`${USAGE}\n`);
        return 0;
    }
    if (flags.dryRun) {
        printDryRun(flags);
        return 0;
    }

    process.env.NODE_TLS_REJECT_UNAUTHORIZED ??= "0";
    const rec = new Recorder(flags.json);
    let server = null;
    let url = flags.baseUrl;
    let port;
    if (url === undefined) {
        server = await startServer();
        url = server.url;
        port = server.port;
        stderrLine(`server: pid ${server.pid} on ${url} (cwd ${server.scratch})`);
    } else {
        port = Number(new URL(url).port);
        if (flags.pid === undefined) {
            throw new Error("--base-url needs --pid so the driver samples the right process");
        }
    }
    const pid = flags.pid ?? server.pid;

    const run = newRun(flags, url, port);
    const baseline = readProcSample(pid);
    run.baselineRssMb = baseline === null ? null : round1(baseline.rssKb / 1024);
    rec.write({ type: "config", seats: flags.seats, matches: flags.matches, stages: flags.stages, warm_s: flags.warm, hold_s: flags.hold, seed: flags.seed, guards: GUARDS, pid, url });

    const stages = flags.stages.length > 0 ? flags.stages : [flags.matches];
    const summaries = [];
    let aborted = false;

    const shutdown = () => {
        for (const worker of run.workers) worker.close();
        stopServer(server);
    };
    process.on("SIGINT", () => {
        shutdown();
        process.exit(130);
    });

    try {
        for (const stage of stages) {
            const stageLabel = `${stage}x${flags.seats}`;
            stderrLine(`stage ${stageLabel}: adding matches up to ${stage}`);
            const summary = await runStage({
                flags,
                run,
                rec,
                server: { pid, logPath: server?.logPath ?? null },
                stageMatches: stage,
                stageLabel,
                stageFinish: flags.finishAfter,
            });
            summaries.push(summary);
            rec.write(summary);
            stderrLine(
                `stage ${stageLabel}: ${summary.matches} matches, RSS ${summary.rss_mb_peak} MB, ` +
                    `CPU ${summary.cpu_pct_avg}% avg / ${summary.cpu_pct_peak}% peak, ` +
                    `${summary.frames_per_s_peak} frames/s, max gap ${summary.max_gap_ms} ms`,
            );
            if (summary.first_limit === "max_conn_per_ip") {
                stderrLine("stopping the ramp: the per-IP connection guard, not capacity");
                aborted = true;
                break;
            }
        }
    } finally {
        const metric = server === null ? { tickMetric: false, lagMetric: false, stallWarn: 0, errorLines: 0, warnLines: 0 } : logMetricState(server.logPath);
        const final = {
            type: "final",
            stages: summaries.map((summary) => summary.stage),
            guards: run.guards,
            guard_labels: [...new Set(run.guards.map((guard) => guard.kind))],
            aborted_on_guard: aborted,
            first_limit: run.guards.length === 0 ? null : run.guards[0].kind,
            auth_pacer: { capacity: GUARDS.authBurst, rate: GUARDS.authRps, waits: run.authBucket.waits, total_wait_ms: Math.round(run.authBucket.totalWaitMs) },
            ws_pacer: { capacity: PACED_WS_BURST, rate: PACED_WS_RPS, waits: run.wsBucket.waits, total_wait_ms: Math.round(run.wsBucket.totalWaitMs) },
            server_log_metrics: metric,
            tick_p99: summaries.at(-1)?.tick_p99 ?? null,
            lag_p99: summaries.at(-1)?.lag_p99 ?? null,
        };
        rec.write(final);
        printTable(summaries);
        if (run.guards.length > 0) {
            for (const guard of run.guards.slice(0, 10)) {
                process.stdout.write(
                    `guard: ${guard.kind} at match ${guard.match} (${guard.matches} active, ${guard.seats} seats) — ${guard.detail}\n`,
                );
            }
        }
        process.stdout.write(
            `server log: ${server === null ? "(attached, not owned)" : server.logPath}\n` +
                `jsonl: ${flags.json ?? "(not written)"}\n`,
        );
        shutdown();
    }
    return 0;
}

main()
    .then((code) => process.exit(code))
    .catch((error) => {
        stderrLine(`error: ${error.message ?? error}`);
        process.exit(1);
    });
