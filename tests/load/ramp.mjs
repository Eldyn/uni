#!/usr/bin/env node
// Real-socket load driver for UNI. Node >= 22, zero dependencies.
//
// One guest, one WebSocket and one lobby per concurrent match. The host seat
// never chooses a card: it draws, keeps a parked play/keep draw, or passes a
// window the protocol offers. Everything else is bots and the turn timer.
//
//   node tests/load/ramp.mjs --stages=5,10 --seats=16 --warm=30 --hold=120 \
//     --json=docs/handoffs/perf/load-2026-11-29-ramp-16.jsonl
//   node tests/load/ramp.mjs --report=that.jsonl > docs/handoffs/perf/doc.md
//
// See tests/load/README.md for the stages, the guards, the exit codes and the
// numbers this prints. The spawned server always gets `UNI_TICK_METRICS=1` and
// prints one `[Metrics]` window line every 10 s; this driver pools those
// windows over each stage's hold and reports the tick, bot-turn and loop-lag
// percentiles next to the `/proc` numbers.
//
// Exit codes: 0 every stage completed, 2 a stage stopped at a server guard,
// 3 a harness failure (server exit, socket drop, stall, failed sample), 1 a
// driver error, 130/143/129 SIGINT/SIGTERM/SIGHUP.

import { spawn, execFileSync } from "node:child_process";
import crypto from "node:crypto";
import fs from "node:fs";
import https from "node:https";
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
  --json=FILE        write JSONL samples + summary here (truncates)
  --report=FILE      render the markdown report from JSONL file(s), no run
  --dry-run          print the plan and the paced guest schedule, connect nothing
  --stages=A,B,C     ramp stages; each adds matches and keeps the old ones
  --stage-matches=A,B  ramp stages that stop at the first failing stage
  --rate-auth-burst=N  RATE_AUTH_BURST the server runs with (default 10)
  --rate-auth-rps=N    RATE_AUTH_RPS the server runs with (default 0.5)
  --rate-ws-burst=N    RATE_WS_BURST the server runs with (default 30)
  --rate-ws-rps=N      RATE_WS_RPS the server runs with (default 15)
  --connect-rate=N   WS upgrades per second, burst one second (0 = unpaced)
  --stagger-ms=N     delay between match starts while building a stage (default 50)
  --server-env=K=V   environment for the spawned server, repeatable
  --server-rss-limit-mb=N  abort when the server RSS passes this (default 0 = off)
  --driver-rss-limit-mb=N  abort when the driver RSS passes this (default 0 = off)
  --create-limit-s=N fail a stage whose creation takes longer than this (default 300)
  --criteria=design|load  acceptance lines: design 2.5 or the load card (default design)
  --base-url=URL     drive an already running server (no spawn)
  --pid=N            sample this server PID instead of the spawned one
  --match-timeout=S  flag a started match still running after this long (default 600)
  --finish-after=K   end a stage early once K more matches have finished (0 = off)
  --start-delay=MS   test hook: wait this long after the spawn before probing
  --trace            record every match_state frame summary in the JSONL
  --verbose          print per-match errors on stderr
  --help             this text`;

const EXIT = { ok: 0, driverError: 1, guardStopped: 2, harnessFailure: 3 };

function parseArgs(argv) {
    const flags = {
        stages: [],
        stageMatches: [],
        matches: 1,
        seats: 4,
        warm: 20,
        hold: 60,
        seed: 7,
        finishAfter: 0,
        matchTimeout: 600,
        startDelay: 0,
        connectRate: 0,
        staggerMs: 50,
        serverEnv: {},
        serverRssLimitMb: 0,
        driverRssLimitMb: 0,
        createLimitS: 300,
        criteria: "design",
    };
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
            case "report":
                flags.report = value.split(",").filter((file) => file.length > 0);
                break;
            case "stages":
                flags.stages = value.split(",").map(Number).filter((n) => n > 0);
                break;
            case "stage-matches":
                flags.stageMatches = value.split(",").map(Number).filter((n) => n > 0);
                break;
            case "rate-auth-burst":
                flags.rateAuthBurst = Number(value);
                break;
            case "rate-auth-rps":
                flags.rateAuthRps = Number(value);
                break;
            case "rate-ws-burst":
                flags.rateWsBurst = Number(value);
                break;
            case "rate-ws-rps":
                flags.rateWsRps = Number(value);
                break;
            case "connect-rate":
                flags.connectRate = Number(value);
                break;
            case "stagger-ms":
                flags.staggerMs = Number(value);
                break;
            case "server-env": {
                const split = value.indexOf("=");
                if (split <= 0) throw new Error(`--server-env needs KEY=VALUE, got ${value}`);
                const key = value.slice(0, split);
                if (!/^[A-Z][A-Z0-9_]*$/.test(key)) throw new Error(`--server-env key ${key} is not an env name`);
                flags.serverEnv[key] = value.slice(split + 1);
                break;
            }
            case "server-rss-limit-mb":
                flags.serverRssLimitMb = Number(value);
                break;
            case "driver-rss-limit-mb":
                flags.driverRssLimitMb = Number(value);
                break;
            case "create-limit-s":
                flags.createLimitS = Number(value);
                break;
            case "criteria":
                if (value !== "design" && value !== "load") {
                    throw new Error("--criteria must be design or load");
                }
                flags.criteria = value;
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
            case "start-delay":
                flags.startDelay = Number(value);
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
    if (flags.stageMatches.length > 0) {
        if (flags.stages.length > 0) {
            throw new Error("--stages and --stage-matches are two ramps; pick one");
        }
        flags.stageMatches = [...new Set(flags.stageMatches)].sort((a, b) => a - b);
    }
    for (const name of ["rateAuthBurst", "rateAuthRps", "rateWsBurst", "rateWsRps"]) {
        if (flags[name] !== undefined && !(Number.isFinite(flags[name]) && flags[name] > 0)) {
            throw new Error(`--${name.replace(/[A-Z]/g, (c) => `-${c.toLowerCase()}`)} must be a positive number`);
        }
    }
    for (const name of ["connectRate", "staggerMs", "serverRssLimitMb", "driverRssLimitMb", "createLimitS"]) {
        if (!Number.isFinite(flags[name]) || flags[name] < 0) {
            throw new Error(`--${name.replace(/[A-Z]/g, (c) => `-${c.toLowerCase()}`)} must be zero or positive`);
        }
    }
    // The scratch folder owns these: a flag that moves them would break the
    // isolation from the owner's server (port, DB, certs, .env).
    for (const key of Object.keys(flags.serverEnv)) {
        if (["PORT", "DB_PATH", "SSL_CERT_PATH", "SSL_KEY_PATH", "FRONTEND_PATH", "UNI_MODS_DIR", "UNI_AVATAR_CATALOGUE", "UNI_TICK_METRICS"].includes(key)) {
            throw new Error(`--server-env ${key} is set by the driver, not by a flag`);
        }
    }
    // The driver reports tick percentiles from this flag or nothing.
    if (flags.stageMatches.length > 0) flags.stopOnStageFail = true;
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
    rateExplicit: false, // a rate flag stated the bucket, so a 429 is a mismatch
};

// Stay under the server's buckets: the same IP shares them across sockets.
// The pacer keeps 5 % of margin, so a slow test clock cannot make the driver
// and the server disagree at the boundary; a 429 then means the flags and the
// server disagree, not that the pacer clipped a bucket.
const PACER_MARGIN = 0.95;
const PACED = { authBurst: 9, authRps: 0.5, wsBurst: 28, wsRps: 14 };

/**
 * Applies the bucket and cap flags, then re-derives the pacer. The caps the
 * driver only reads (`MAX_CONN_PER_IP`, `MAX_LOBBIES`) come from `--server-env`
 * when the driver spawns the server, else from this process's environment.
 */
function applyGuardFlags(flags) {
    // A rate flag describes the server the driver talks to. When both are
    // given they must agree, and when the driver spawns that server the flag
    // also sets its environment: a pacer cannot describe a bucket the server
    // does not have.
    const align = (flag, key, value) => {
        const env = flags.serverEnv;
        if (value === undefined) return;
        if (env[key] !== undefined && Number(env[key]) !== Number(value)) {
            throw new Error(`${key}=${env[key]} in --server-env but ${flag}=${value}: they must match`);
        }
        env[key] = String(value);
    };
    align("--rate-auth-burst", "RATE_AUTH_BURST", flags.rateAuthBurst);
    align("--rate-auth-rps", "RATE_AUTH_RPS", flags.rateAuthRps);
    align("--rate-ws-burst", "RATE_WS_BURST", flags.rateWsBurst);
    align("--rate-ws-rps", "RATE_WS_RPS", flags.rateWsRps);
    if (flags.rateAuthBurst !== undefined) {
        GUARDS.authBurst = flags.rateAuthBurst;
        GUARDS.rateExplicit = true;
    }
    if (flags.rateAuthRps !== undefined) {
        GUARDS.authRps = flags.rateAuthRps;
        GUARDS.rateExplicit = true;
    }
    if (flags.rateWsBurst !== undefined) {
        GUARDS.wsBurst = flags.rateWsBurst;
        GUARDS.rateExplicit = true;
    }
    if (flags.rateWsRps !== undefined) {
        GUARDS.wsRps = flags.rateWsRps;
        GUARDS.rateExplicit = true;
    }
    const env = flags.serverEnv ?? {};
    const cap = (key, fallback) => {
        const raw = env[key] ?? process.env[key];
        const number = raw === undefined ? fallback : Number(raw);
        if (!Number.isFinite(number) || number <= 0) throw new Error(`${key}=${raw} is not a positive number`);
        return number;
    };
    GUARDS.maxConnPerIp = cap("MAX_CONN_PER_IP", GUARDS.maxConnPerIp);
    GUARDS.maxLobbies = cap("MAX_LOBBIES", GUARDS.maxLobbies);
    PACED.authBurst = Math.max(1, Math.floor(GUARDS.authBurst * PACER_MARGIN));
    PACED.authRps = Math.max(0.01, GUARDS.authRps * PACER_MARGIN);
    PACED.wsBurst = Math.max(1, Math.floor(GUARDS.wsBurst * PACER_MARGIN));
    PACED.wsRps = Math.max(0.01, GUARDS.wsRps * PACER_MARGIN);
    return GUARDS;
}

// The lobby's seat count is not in LobbyUpdateSettingsPayload (contract/
// asyncapi.yaml) although the server reads it from that patch. The driver
// sends it because a 16-seat lobby cannot be created otherwise, and verifies
// the echo of `lobby.settings.max_players` before it starts the match.
const SEAT_COUNT_FIELD = "max_players";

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

function driverCommit(root) {
    try {
        return execFileSync("git", ["rev-parse", "--short", "HEAD"], {
            cwd: root,
            encoding: "utf8",
        }).trim();
    } catch {
        return "unknown";
    }
}

/** One in-memory JSONL sink, flushed on every record. */
class Recorder {
    constructor(file) {
        this.file = file;
        if (file !== undefined) {
            fs.mkdirSync(path.dirname(path.resolve(file)), { recursive: true });
            fs.writeFileSync(file, "");
        }
    }

    write(record) {
        const line = JSON.stringify({ t_ms: Math.round(now()), ...record });
        if (this.file !== undefined) fs.appendFileSync(this.file, `${line}\n`);
    }
}

/**
 * Token bucket shared by every client of one IP, shaped like the server's
 * RateLimiter: capacity tokens, `rate` tokens per second, first come first
 * served.
 */
class TokenBucket {
    constructor(capacity, rate) {
        this.capacity = capacity;
        this.rate = rate;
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
    constructor(socket, onFrame, onClose) {
        this.socket = socket;
        this.onFrame = onFrame;
        this.onClose = onClose;
        this.buffer = Buffer.alloc(0);
        this.onError = undefined;
        this.fragments = [];
        this.fragmentText = false;
        this.pendingWireBytes = 0;
        this.controlBytes = 0;
        this.lastError = null;
        this.closed = false;
        this.closing = false;
        socket.on("data", (chunk) => this.onData(chunk));
        socket.on("error", (error) => {
            this.lastError = error;
        });
        socket.on("close", () => {
            this.closed = true;
            if (this.onClose !== undefined) this.onClose();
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
            this.controlBytes += wireBytes;
            this.writeFrame(0xa, payload);
            return;
        }
        if (opcode === 0xa) {
            this.controlBytes += wireBytes;
            return;
        }
        if (opcode === 0x8) {
            this.controlBytes += wireBytes;
            this.closed = true;
            this.socket.end();
            return;
        }
        if (opcode === 0x0) {
            this.fragments.push(payload);
            this.pendingWireBytes += wireBytes;
            if (!fin) return;
            const text = Buffer.concat(this.fragments).toString("utf8");
            const total = this.pendingWireBytes;
            const isText = this.fragmentText;
            this.fragments = [];
            this.pendingWireBytes = 0;
            this.fragmentText = false;
            if (isText) this.deliver(text, total);
            return;
        }
        if (!fin) {
            this.fragmentText = opcode === 0x1;
            this.fragments = [payload];
            this.pendingWireBytes = wireBytes;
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
        this.closing = true;
        try {
            this.writeFrame(0x8, Buffer.alloc(0));
        } catch {
            // a socket already torn down by the peer needs no close frame
        }
        this.closed = true;
        this.socket.end();
    }
}

function sniName(host) {
    return net.isIP(host) === 0 ? host : undefined;
}

/**
 * Opens one WebSocket: TCP/TLS connect, HTTP upgrade with the guest cookie,
 * then frame reads. Resolves with the client or rejects with a tagged error so
 * the caller can tell a guard from a plain failure. `insecure` is set only for
 * a loopback target with the scratch self-signed certificate.
 */
function openSocket({ host, port, token, onFrame, onClose, onError, timeoutMs = 15000, insecure }) {
    return new Promise((resolve, reject) => {
        const key = crypto.randomBytes(16).toString("base64");
        const socket = tls.connect(
            { host, port, rejectUnauthorized: !insecure, servername: sniName(host) },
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
            const client = new WsClient(socket, onFrame, onClose);
            client.onError = onError;
            if (rest.length > 0) client.onData(rest);
            resolve(client);
        };

        socket.once("data", onHead);
        socket.on("error", (error) => fail(error));
    });
}

function isLoopbackHost(hostname) {
    return hostname === "127.0.0.1" || hostname === "::1" || hostname === "[::1]" || hostname === "localhost";
}

/**
 * `POST /auth/guest` over https with the TLS decision of this run. Node's
 * `fetch` cannot take a per-request certificate policy, so this uses
 * `https.request` and keeps `NODE_TLS_REJECT_UNAUTHORIZED` out of the process.
 */
function guestAuth({ host, port, insecure }) {
    return new Promise((resolve, reject) => {
        const request = https.request(
            {
                host,
                port,
                path: "/auth/guest",
                method: "POST",
                rejectUnauthorized: !insecure,
                servername: sniName(host),
                headers: { "content-length": "0" },
                timeout: 15000,
            },
            (response) => {
                const chunks = [];
                response.on("data", (chunk) => chunks.push(chunk));
                response.on("end", () => {
                    resolve({
                        status: response.statusCode,
                        setCookie: response.headers["set-cookie"] ?? [],
                        body: Buffer.concat(chunks).toString("utf8"),
                    });
                });
            },
        );
        request.on("timeout", () => request.destroy(new Error("guest auth timeout")));
        request.on("error", reject);
        request.end();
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
 * owner's server (port 9999) is never touched. The handle is registered with
 * `active.server` before the spawn, so a signal during the start wait can kill
 * the child and remove the folder.
 */
async function startServer(flags) {
    const root = repoRoot();
    const binary = process.env.UNI_SERVER_BIN ?? path.join(root, "build/Release/uni_server");
    if (!fs.existsSync(binary)) {
        throw new Error(`uni_server not built at ${binary} (see tests/load/README.md)`);
    }
    for (const name of ["cert.pem", "key.pem"]) {
        const cert = path.join(root, name);
        if (!fs.existsSync(cert)) {
            throw new Error(`${name} missing at ${cert} (run scripts/worktree-setup.sh)`);
        }
    }
    const port = await freePort();
    const scratch = fs.mkdtempSync(path.join(os.tmpdir(), "uni-load-"));
    const server = {
        scratch,
        port,
        pid: null,
        child: null,
        exited: null,
        logPath: path.join(scratch, "server.log"),
        host: "127.0.0.1",
        url: null,
        insecure: true,
        owned: true,
    };
    server.url = `https://${server.host}:${port}`;
    active.server = server;
    let logFd = null;
    try {
        for (const name of ["avatar", "mods", "public", "scenes", "contract"]) {
            const target = path.join(root, name);
            if (fs.existsSync(target)) fs.symlinkSync(target, path.join(scratch, name));
        }
        logFd = fs.openSync(server.logPath, "a");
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
            // Explicit, never inherited: the metric lines are the point here.
            UNI_TICK_METRICS: "1",
            // The caps the card states, as the server reads them.
            ...(flags.serverEnv ?? {}),
        };
        // stdbuf makes the server's stdout line-buffered, so the log is readable
        // while it runs; without it the C library blocks at 4 KB.
        const stdbuf = ["/usr/bin/stdbuf", "/bin/stdbuf"].find((candidate) => fs.existsSync(candidate));
        const command = stdbuf ?? binary;
        const args = stdbuf === undefined ? [] : ["-oL", "-eL", binary];
        const child = spawn(command, args, {
            cwd: scratch,
            env,
            detached: true,
            stdio: ["ignore", logFd, logFd],
        });
        server.child = child;
        server.pid = child.pid;
        child.unref();
        fs.closeSync(logFd);
        logFd = null;
        child.on("exit", (code, signal) => {
            server.exited = { code, signal };
            const run = active.run;
            if (run === null || run.shuttingDown) return;
            recordFailure(run, "server_exit", `uni_server exited during the run (code=${code} signal=${signal})`, {
                abort: true,
            });
        });
        stderrLine(`server: pid ${child.pid} on ${server.url} (cwd ${scratch})`);

        if (flags.startDelay > 0) await sleep(flags.startDelay);
        const deadline = now() + 60000;
        for (;;) {
            if (server.exited !== null) {
                throw new Error(
                    `uni_server exited ${server.exited.code} signal=${server.exited.signal}\n${readTail(server.logPath, 20)}`,
                );
            }
            if (await portOpen(server)) break;
            if (now() > deadline) {
                throw new Error(`uni_server did not listen within 60 s\n${readTail(server.logPath, 20)}`);
            }
            await sleep(250);
        }
        return server;
    } catch (error) {
        stopServer(server);
        removeScratch(server);
        recordFailure(active.run, "server_start_failed", String(error.message ?? error), { abort: true });
        throw error;
    }
}

function portOpen(server) {
    return new Promise((resolve) => {
        const probe = tls.connect(
            { host: server.host, port: server.port, rejectUnauthorized: !server.insecure },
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
}

function readTail(file, lines) {
    try {
        return fs.readFileSync(file, "utf8").trimEnd().split("\n").slice(-lines).join("\n");
    } catch {
        return "";
    }
}

function serverGroupAlive(pid) {
    try {
        process.kill(-pid, 0);
        return true;
    } catch {
        return false;
    }
}

function signalServer(server, signal) {
    if (server?.pid === null || server?.pid === undefined) return;
    try {
        process.kill(-server.pid, signal);
    } catch {
        try {
            process.kill(server.pid, signal);
        } catch {
            // already gone
        }
    }
}

/** SIGTERM the child's process group, wait, then SIGKILL. Blocking on purpose:
 * it also runs from a signal handler, where the event loop is about to stop. */
function stopServer(server) {
    if (server === null || server.pid === null) return;
    if (server.exited !== null) return;
    signalServer(server, "SIGTERM");
    const deadline = now() + 5000;
    while (now() < deadline) {
        if (!serverGroupAlive(server.pid)) return;
        Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 100);
    }
    signalServer(server, "SIGKILL");
}

function removeScratch(server) {
    if (server?.scratch === undefined) return;
    try {
        fs.rmSync(server.scratch, { recursive: true, force: true });
    } catch {
        // a leftover folder is reported by the caller, not fatal
    }
}

// ---------------------------------------------------------------------------
// /proc sampling: RSS, high-water RSS and CPU of the server, 1 Hz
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
            rssKb: rss === null ? null : Number(rss[1]),
            hwmKb: hwm === null ? null : Number(hwm[1]),
            threads: threads === null ? null : Number(threads[1]),
            cpuTicks: Number(fields[11]) + Number(fields[12]),
        };
    } catch {
        return null;
    }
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

const STALL_WARN = /\[WARN *\] \[DbWorker\] task '.*' still running after/;

/** Counts the windows and WARN/ERROR lines in the tail of the server log. */
function logMetricState(logPath) {
    const text = readTailAll(logPath);
    let windows = 0;
    let lagWindows = 0;
    let stallWarn = 0;
    for (const line of text.split("\n")) {
        const window = parseMetricsWindow(line);
        if (window !== null) {
            windows += 1;
            if (window.lag !== null) lagWindows += 1;
            continue;
        }
        if (STALL_WARN.test(stripAnsi(line))) stallWarn += 1;
    }
    return {
        windows,
        tick_metric: windows > 0,
        lag_metric: lagWindows > 0,
        stall_warn: stallWarn,
        error_lines: (text.match(/\[ERROR\]/g) ?? []).length,
        warn_lines: (text.match(/\[WARN *\]/g) ?? []).length,
    };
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

function stampMs(text) {
    const stamp = /\[(\d{2}):(\d{2}):(\d{2})\.(\d{3})\]/.exec(text);
    if (stamp === null) return null;
    return (
        Number(stamp[1]) * 3600000 +
        Number(stamp[2]) * 60000 +
        Number(stamp[3]) * 1000 +
        Number(stamp[4])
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

/** `kinds{bot_turn:actions=0,broadcasts=28,state_bytes=117311;...}` */
function parseKinds(text) {
    const kinds = {};
    if (text === null) return kinds;
    for (const entry of text.split(";")) {
        const split = entry.indexOf(":");
        if (split <= 0) continue;
        const name = entry.slice(0, split);
        const body = entry.slice(split + 1);
        const field = (key) => Number(new RegExp(`${key}=(\\d+)`).exec(body)?.[1] ?? 0);
        kinds[name] = {
            actions: field("actions"),
            broadcasts: field("broadcasts"),
            state_bytes: field("state_bytes"),
        };
    }
    return kinds;
}

function parseMetricsWindow(line) {
    const plain = stripAnsi(line);
    const window = /\[Metrics\] window=(\d+)s (.*)$/.exec(plain);
    if (window === null) return null;
    const body = window[2];
    const tickText = histogramField(body, "uni_match_tick_us");
    if (tickText === null) return null;
    const botText = histogramField(body, "uni_bot_turn_us");
    const lagText = histogramField(body, "uni_loop_lag_ms");
    const sendsText = histogramField(body, "sends");
    const kindsText = histogramField(body, "kinds");
    const send = (name) => Number(new RegExp(`${name}=(\\d+)`).exec(sendsText ?? "")?.[1] ?? 0);
    return {
        at_ms: stampMs(plain),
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
        kinds: parseKinds(kindsText),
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

/** Sums the `kinds` counters of the windows in one span. */
function poolKinds(windows) {
    const totals = {};
    for (const window of windows) {
        for (const [name, stats] of Object.entries(window.kinds ?? {})) {
            const total = (totals[name] ??= { actions: 0, broadcasts: 0, state_bytes: 0 });
            total.actions += stats.actions;
            total.broadcasts += stats.broadcasts;
            total.state_bytes += stats.state_bytes;
        }
    }
    const sorted = Object.entries(totals).sort((a, b) => b[1].broadcasts - a[1].broadcasts);
    return { total: sorted.length, by_kind: Object.fromEntries(sorted) };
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
        kinds: { total: 0, by_kind: {} },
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
        if (!STALL_WARN.test(plain)) continue;
        if (inside(stampMs(plain))) stallWarn += 1;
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
        kinds: poolKinds(windows),
        stall_warn: stallWarn,
    };
}

// The host may draw from a state frame the server already moved past under a
// 900 ms throttle; the server refuses with `cannot_draw` and the next frame
// (or the AFK timer) settles the turn. Not a harness failure.
const EXPECTED_REFUSALS = new Set(["cannot_draw"]);

// ---------------------------------------------------------------------------
// One match: guest -> socket -> lobby -> bots -> start -> watch -> restart
// ---------------------------------------------------------------------------

/** Hand size of the seat named `username`, for `--trace`. */
function readerHand(state, username) {
    const seats = Array.isArray(state.players) ? state.players : [];
    const seat = seats.find((player) => player.username === username || player.name === username);
    if (seat === undefined || !Array.isArray(seat.hand)) return null;
    return seat.hand.length;
}

class MatchWorker {
    constructor({ index, flags, run, rec }) {
        this.index = index;
        this.flags = flags;
        this.run = run;
        this.rec = rec;
        this.name = `load${flags.seed}m${index}`;
        this.username = null;
        this.token = null;
        this.socket = null;
        this.inMatch = false;
        this.finished = 0;
        this.restarts = 0;
        this.startAttempts = 0;
        this.readyRetries = 0;
        this.alreadyStartedRetries = 0;
        this.readySeen = false;
        this.seatCount = null;
        this.errors = [];
        this.guarded = new Set();
        this.requestSeq = 0;
        this.frames = 0;
        this.bytes = 0;
        this.lastFrameAt = 0;
        this.maxGapMs = 0;
        this.lastActKey = "";
        this.lastParkKey = "";
        this.lastActAt = Number.NEGATIVE_INFINITY;
        this.respondedWindows = new Set();
        this.readiedForKey = -1;
        this.buildMs = 0;
        this.dead = false;
        this.refused = false;
        this.matchStartedAt = 0;
        this.lobbyJoined = false;
        this.lobbyUpdated = false;
        this.botsFilled = false;
        this.botCount = 0;
        this.hand = null;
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

    /** One guard record per worker and kind: a 429 retry loop must not write
     * one line per attempt. */
    guard(kind, detail) {
        if (this.guarded.has(kind)) return;
        this.guarded.add(kind);
        this.run.guards.push({
            kind,
            stage_index: this.run.stageIndex,
            stage_tag: this.run.stageTag,
            match: this.index + 1,
            matches: this.run.active,
            seats: this.flags.seats,
            detail,
        });
        this.rec.write({
            type: "guard",
            stage_index: this.run.stageIndex,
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
        // The pacer runs 5 % under the stated bucket, so a bucket the flags
        // describe cannot fire: the flags and the server disagree.
        if (GUARDS.rateExplicit && (kind === "auth_bucket" || kind === "ws_action_bucket")) {
            recordFailure(
                this.run,
                "rate_mismatch",
                `${kind} fired although the rate flags state that bucket — the flags do not match the server: ${detail}`,
                { abort: true },
            );
        }
    }

    fail(stage, detail) {
        this.errors.push({ stage, detail });
        recordFailure(this.run, "worker_error", `match ${this.index + 1} ${stage}: ${detail}`, {
            match: this.index + 1,
        });
        this.rec.write({
            type: "error",
            stage_index: this.run.stageIndex,
            stage,
            detail,
            match_index: this.index + 1,
        });
        if (this.flags.verbose) stderrLine(`match ${this.index + 1} ${stage}: ${detail}`);
    }

    restartFailed(detail) {
        this.run.restartFailures += 1;
        this.run.stalls += 1;
        recordFailure(this.run, "restart_failed", `match ${this.index + 1}: ${detail}`, {
            match: this.index + 1,
        });
        this.rec.write({
            type: "restart_failed",
            stage_index: this.run.stageIndex,
            match_index: this.index + 1,
            detail,
        });
        stderrLine(`match ${this.index + 1}: restart failed — ${detail}`);
    }

    async authenticate() {
        for (let attempt = 0; attempt < 30; attempt++) {
            await this.run.authBucket.take();
            const res = await guestAuth(this.run);
            if (res.status === 200) {
                let body;
                try {
                    body = JSON.parse(res.body);
                } catch {
                    throw new Error("guest auth returned no JSON body");
                }
                if (typeof body.username !== "string" || body.username.length === 0) {
                    throw new Error("guest auth returned no username (the host seat could never act)");
                }
                this.username = body.username;
                for (const cookie of res.setCookie) {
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
                if (this.run.connectBucket !== null) await this.run.connectBucket.take();
                this.socket = await openSocket({
                    host: this.run.host,
                    port: this.run.port,
                    token: this.token,
                    insecure: this.run.insecure,
                    onFrame: (text, bytes) => this.onFrame(text, bytes),
                    onClose: () => this.onClose(),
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
                    this.refused = true;
                    this.run.guardRefused += 1;
                    return;
                }
                if (attempt === 4) throw error;
                await sleep(500 * (attempt + 1));
            }
        }
    }

    /** A socket that closes after the upgrade is a disconnect, not a refusal. */
    onClose() {
        if (this.socket !== null && this.socket.closing) return;
        if (this.run.shuttingDown || this.dead) return;
        this.dead = true;
        this.run.disconnects += 1;
        const reason = this.socket?.lastError?.message ?? "peer closed the socket";
        recordFailure(this.run, "disconnect", `match ${this.index + 1}: ${reason}`, {
            match: this.index + 1,
        });
        this.rec.write({
            type: "disconnect",
            stage_index: this.run.stageIndex,
            match_index: this.index + 1,
            detail: reason,
        });
        stderrLine(`match ${this.index + 1}: disconnected — ${reason}`);
    }

    async send(action, extra = {}) {
        if (this.socket === null || this.socket.closed) return;
        await this.run.wsBucket.take();
        this.requestSeq += 1;
        this.socket.sendText(
            JSON.stringify({ action, request_id: `${action}-${this.index}-${this.requestSeq}`, ...extra }),
        );
    }

    async startMatch() {
        this.startAttempts += 1;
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
            if (gap > this.run.stageMaxGapMs) this.run.stageMaxGapMs = gap;
        }
        this.lastFrameAt = at;

        if (text.length > 512 * 1024) return;
        let msg;
        try {
            msg = JSON.parse(text);
        } catch {
            if (this.flags.trace) {
                this.rec.write({
                    type: "frame_unparsed",
                    stage_index: this.run.stageIndex,
                    match_index: this.index + 1,
                    head: text.slice(0, 160),
                });
            }
            return;
        }
        const action = msg.action;
        if (this.flags.trace && this.frames < 200) {
            this.rec.write({
                type: "frame",
                stage_index: this.run.stageIndex,
                match_index: this.index + 1,
                action: action ?? null,
                id: msg.id ?? null,
                len: text.length,
            });
        }

        if (action === "lobby_joined" || action === "lobby_updated") {
            this.lobbyJoined = true;
            if (action === "lobby_updated") this.lobbyUpdated = true;
            const lobby = msg.lobby;
            const seen = lobby?.settings?.bot_count;
            if (typeof seen === "number" && seen > this.botCount) {
                this.botCount = seen;
                if (seen >= this.flags.seats - 1) this.botsFilled = true;
            }
            const maxPlayers = lobby?.settings?.[SEAT_COUNT_FIELD];
            if (typeof maxPlayers === "number") this.seatCount = maxPlayers;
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
                this.readyRetries = 0;
                this.alreadyStartedRetries = 0;
                return;
            }
            return;
        }

        if (action === "match_over") {
            this.inMatch = false;
            this.finished += 1;
            this.run.finished += 1;
            this.rec.write({
                type: "match_over",
                stage_index: this.run.stageIndex,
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
                    stage_index: this.run.stageIndex,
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
                this.alreadyStartedRetries += 1;
                if (this.alreadyStartedRetries > 6) {
                    this.restartFailed(`match_already_started after ${this.alreadyStartedRetries} attempts`);
                    return;
                }
                await sleep(750);
                await this.startMatch();
                return;
            }
            if (code === "not_enough_ready") {
                // The host stays ready across rematches; a refusal here is the
                // teardown race after match_over, so retry the start alone.
                this.readyRetries += 1;
                if (this.readyRetries > 6) {
                    this.restartFailed(`not_enough_ready after ${this.readyRetries} attempts`);
                    return;
                }
                await sleep(750);
                await this.startMatch();
                return;
            }
            if (code === "internal_error" && this.run.lobbiesCreated >= GUARDS.maxLobbies) {
                this.guard("max_lobbies", `lobby_create refused with MAX_LOBBIES=${GUARDS.maxLobbies}`);
                this.dead = true;
                return;
            }
            if (EXPECTED_REFUSALS.has(code)) {
                this.run.actionRefusals += 1;
                this.rec.write({
                    type: "action_refused",
                    stage_index: this.run.stageIndex,
                    match_index: this.index + 1,
                    code,
                });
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
            // A window without an id is identified by the sequence watermark,
            // so a second one is answered instead of being dropped as a repeat.
            const key = id === undefined ? `seq:${state.seq_watermark ?? "?"}` : String(id);
            if (window.targets.includes(this.username) && !this.respondedWindows.has(key)) {
                this.respondedWindows.add(key);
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
        if (!(await this.waitUntil(() => this.lobbyJoined, 10000))) {
            throw new Error("lobby_joined did not arrive within 10 s");
        }
        await this.send("lobby_update_settings", {
            [SEAT_COUNT_FIELD]: this.flags.seats,
            bot_count: botCount,
        });
        if (!(await this.waitUntil(() => this.lobbyUpdated, 5000))) {
            throw new Error("lobby_updated did not arrive after lobby_update_settings");
        }
        if (this.seatCount !== this.flags.seats) {
            throw new Error(
                `seat count not applied: asked ${this.flags.seats}, lobby reports ${this.seatCount}`,
            );
        }
        if (!(await this.waitUntil(() => this.botsFilled, 10000))) {
            throw new Error(`bots never filled ${botCount} seats`);
        }
        await this.send("lobby_toggle_ready");
        await this.waitUntil(() => this.readySeen === true, 3000);
        await this.startMatch();
    }

    close() {
        if (this.socket !== null) this.socket.close();
    }
}

// ---------------------------------------------------------------------------
// Run state, failures and exit code
// ---------------------------------------------------------------------------

/** Facts that make the run fail; `abort` also stops the stages at once. */
function recordFailure(run, cause, detail, { abort = false, match = null } = {}) {
    if (run === null) return;
    run.failures.push({ cause, detail, abort, match });
    if (abort) run.fatal = true;
    stderrLine(`FAIL ${cause}: ${detail}`);
}

function exitCodeOf(run, stageStoppedByGuard) {
    if (run.failures.length > 0) return EXIT.harnessFailure;
    if (stageStoppedByGuard) return EXIT.guardStopped;
    return EXIT.ok;
}

function failureSummary(run) {
    const counts = {};
    for (const failure of run.failures) counts[failure.cause] = (counts[failure.cause] ?? 0) + 1;
    return counts;
}

function newRun(flags, url, port, host, insecure) {
    const authBucket = new TokenBucket(PACED.authBurst, PACED.authRps);
    const wsBucket = new TokenBucket(PACED.wsBurst, PACED.wsRps);
    // One second of connections free, then the stated rate: 1000 upgrades must
    // not arrive as one burst and hide the server's accept behaviour.
    const connectBucket =
        flags.connectRate > 0 ? new TokenBucket(flags.connectRate, flags.connectRate) : null;
    return {
        url,
        port,
        host,
        insecure,
        active: 0,
        workers: [],
        guards: [],
        frames: 0,
        bytes: 0,
        stageMaxGapMs: 0,
        finished: 0,
        stalls: 0,
        restartFailures: 0,
        disconnects: 0,
        guardRefused: 0,
        actionRefusals: 0,
        sampleFailures: 0,
        lobbiesCreated: 0,
        samples: [],
        failures: [],
        fatal: false,
        shuttingDown: false,
        stageIndex: 0,
        authBucket,
        wsBucket,
        connectBucket,
    };
}

function guardCounts(guards, stageIndex) {
    const counts = {};
    for (const guard of guards) {
        if (guard.stage_index !== stageIndex) continue;
        counts[guard.kind] = (counts[guard.kind] ?? 0) + 1;
    }
    return counts;
}

function liveWorkers(run) {
    return run.workers.filter((worker) => !worker.dead && !worker.refused);
}

/** Cumulative per-worker counters, so a stage row is a difference of two. */
function countersOf(workers) {
    const sum = (field) => workers.reduce((total, worker) => total + worker[field], 0);
    return {
        frames: sum("frames"),
        bytes: sum("bytes"),
        errors: workers.reduce((total, worker) => total + worker.errors.length, 0),
        host_draws: sum("myTurns"),
        host_keeps: sum("keeps"),
        host_passes: sum("passes"),
        restarts: sum("restarts"),
        matches_finished: sum("finished"),
    };
}

function diffCounters(from, to) {
    const out = {};
    for (const key of Object.keys(to)) out[key] = to[key] - (from[key] ?? 0);
    return out;
}

// ---------------------------------------------------------------------------
// Plan and dry run
// ---------------------------------------------------------------------------

function authSchedule(count) {
    // Token bucket burst 9, refill 0.5/s: the first 9 guests are free, then one
    // every 2 s, one token under the server's 10.
    const schedule = [];
    let tokens = PACED.authBurst;
    let clockMs = 0;
    for (let i = 0; i < count; i++) {
        if (tokens < 1) {
            clockMs += (1 / PACED.authRps) * 1000;
            tokens = Math.min(PACED.authBurst, tokens + 1);
        }
        tokens -= 1;
        schedule.push({ match: i + 1, at_ms: Math.round(clockMs) });
    }
    return schedule;
}

function printDryRun(flags) {
    const stages = flags.stageMatches.length > 0 ? flags.stageMatches : flags.stages.length > 0 ? flags.stages : [flags.matches];
    const actsPerMatch = 6; // create, update_settings, toggle_ready, start, client_ready, ...
    const out = [];
    out.push(
        `plan: seats=${flags.seats} stages=${stages.join(",")} warm=${flags.warm}s hold=${flags.hold}s seed=${flags.seed}`,
    );
    out.push(
        `guard math: MAX_CONN_PER_IP=${GUARDS.maxConnPerIp} clients from one IP, ` +
            `MAX_LOBBIES=${GUARDS.maxLobbies}, auth burst=${GUARDS.authBurst} refill=${GUARDS.authRps}/s, ` +
            `ws burst=${GUARDS.wsBurst} refill=${GUARDS.wsRps}/s`,
    );
    out.push(
        `pacing: auth burst ${PACED.authBurst} then ` +
            (PACED.authRps >= 1 ? `${round1(PACED.authRps)}/s` : `1 per ${round1(1 / PACED.authRps)}s`) +
            `; ws actions ${PACED.wsRps}/s burst ${PACED.wsBurst} shared by all sockets`,
    );
    out.push(
        `guards expected: one socket per match from one IP, so matches 1..${GUARDS.maxConnPerIp} pass and ` +
            `match ${GUARDS.maxConnPerIp + 1} is refused by MAX_CONN_PER_IP; ` +
            `stages above ${GUARDS.maxConnPerIp} need a second source IP or a higher guard; ` +
            `${flags.serverEnv.MAX_CONN_PER_IP === undefined ? "the spawned server keeps its own default" : `spawned MAX_CONN_PER_IP=${flags.serverEnv.MAX_CONN_PER_IP}`}`,
    );
    out.push(
        `build: ${flags.connectRate > 0 ? `${flags.connectRate} WS upgrades/s` : "WS upgrades unpaced"}, ` +
            `one match start every ${flags.staggerMs} ms; ` +
            `${flags.stopOnStageFail === true ? "stop at the first failing stage" : "run every stage"}`,
    );
    out.push(
        `server env: ${Object.entries(flags.serverEnv).map(([key, value]) => `${key}=${value}`).join(" ") || "(none)"}`,
    );
    out.push(
        `abort: server RSS > ${flags.serverRssLimitMb || "off"} MB, driver RSS > ${flags.driverRssLimitMb || "off"} MB, ` +
            `create > ${flags.createLimitS} s`,
    );
    out.push(`criteria: ${flags.criteria}`);
    out.push(
        `server work per stage: bots only except one host socket per match; ` +
            `~${actsPerMatch} paced lobby actions per (re)start per match`,
    );
    out.push(`metrics: the spawned server gets UNI_TICK_METRICS=1 and logs one [Metrics] window every 10 s`);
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
        for (const bucket of buckets) {
            const list = bucket.matches;
            const label =
                list.length > 6 ? `${list[0]}..${list.at(-1)} (${list.length})` : list.join(",");
            out.push(`    t=${bucket.second}s  match ${label}`);
        }
    }
    out.push("");
    out.push("per-sample record: at_ms, rss_kb, rss_mb, hwm, cpu_pct, cpu_ticks, frames/s, bytes/s, max_gap_ms, clients, matches, stage_index, phase");
    out.push("tick/bot/lag percentiles: from the server's [Metrics] windows, pooled per stage hold");
    process.stdout.write(`${out.join("\n")}\n`);
}

// ---------------------------------------------------------------------------
// One stage: build, warm, measured hold, sample throughout
// ---------------------------------------------------------------------------

async function runStage({ flags, run, rec, server, requested, stageIndex }) {
    run.stageIndex = stageIndex;
    run.stageTag = `${requested}x${flags.seats}`;
    run.stageMaxGapMs = 0;
    const stageTag = `${requested}x${flags.seats}`;
    const startCounters = countersOf(run.workers);
    const stallsAtStart = run.stalls;
    const disconnectsAtStart = run.disconnects;
    const refusedAtStart = run.guardRefused;
    const actionRefusalsAtStart = run.actionRefusals;
    const buildStartWall = new Date();
    const buildStart = now();
    const phase = { name: "build", warmUntil: Number.POSITIVE_INFINITY, holdFrom: 0 };
    let holdStartWall = new Date();
    let warmStartWall = new Date();
    let achieved = 0;
    let buildSeconds = 0;
    let createMaxSampleGapMs = 0;
    let lastSampleAt = buildStart;

    let previous = readProcSample(server.pid);
    let previousAt = now();
    let frameCursor = run.frames;
    let byteCursor = run.bytes;

    const sample = () => {
        const at = now();
        const dtS = (at - previousAt) / 1000;
        if (dtS < 0.25) return;
        const proc = readProcSample(server.pid);
        if (proc === null) {
            run.sampleFailures += 1;
            recordFailure(run, "sample_failed", `no /proc/${server.pid} sample at ${Math.round(at)} ms`, {
                abort: true,
            });
            return;
        }
        // The create phase is where a mod scan or a lobby start blocks the
        // host; its longest sample gap is reported apart from the hold.
        const sampleGap = at - lastSampleAt;
        lastSampleAt = at;
        if (phase.name === "build" && sampleGap > createMaxSampleGapMs) createMaxSampleGapMs = sampleGap;
        const driverRssMb = round1(process.memoryUsage().rss / 1048576);
        if (
            flags.serverRssLimitMb > 0 &&
            proc.rssKb !== null &&
            proc.rssKb / 1024 > flags.serverRssLimitMb
        ) {
            recordFailure(
                run,
                "server_rss_limit",
                `server RSS ${round1(proc.rssKb / 1024)} MB passed --server-rss-limit-mb=${flags.serverRssLimitMb} ` +
                    `at stage ${stageTag} (${Math.round(at - buildStart)} ms in)`,
                { abort: true },
            );
        }
        if (flags.driverRssLimitMb > 0 && driverRssMb > flags.driverRssLimitMb) {
            recordFailure(
                run,
                "driver_rss_limit",
                `driver RSS ${driverRssMb} MB passed --driver-rss-limit-mb=${flags.driverRssLimitMb} ` +
                    `at stage ${stageTag} (${Math.round(at - buildStart)} ms in)`,
                { abort: true },
            );
        }
        let cpuPct = 0;
        if (previous !== null && dtS > 0) cpuPct = ((proc.cpuTicks - previous.cpuTicks) / CLK_TCK / dtS) * 100;
        previous = proc;
        previousAt = at;
        const frames = run.frames;
        const bytes = run.bytes;
        const framesPerS = dtS > 0 ? (frames - frameCursor) / dtS : 0;
        const bytesPerS = dtS > 0 ? (bytes - byteCursor) / dtS : 0;
        frameCursor = frames;
        byteCursor = bytes;
        const live = liveWorkers(run).length;
        const record = {
            type: "sample",
            at_ms: Math.round(at),
            stage_index: stageIndex,
            stage: phase.name === "build" ? stageTag : `${live}x${flags.seats}`,
            requested_matches: requested,
            matches: live,
            clients: run.workers.filter((worker) => !worker.dead && !worker.refused && worker.socket !== null).length,
            seats: flags.seats,
            phase: phase.name,
            rss_kb: proc.rssKb,
            rss_mb: proc.rssKb === null ? null : round1(proc.rssKb / 1024),
            hwm_kb: proc.hwmKb,
            hwm_mb: proc.hwmKb === null ? null : round1(proc.hwmKb / 1024),
            driver_rss_mb: driverRssMb,
            cpu_pct: round1(cpuPct),
            cpu_ticks: proc.cpuTicks,
            threads: proc.threads,
            frames,
            bytes,
            frames_per_s: round1(framesPerS),
            bytes_per_s: Math.round(bytesPerS),
            max_gap_ms: Math.round(run.stageMaxGapMs),
            matches_finished: run.finished,
            stalls: run.stalls,
            disconnects: run.disconnects,
            guards: guardCounts(run.guards, stageIndex),
        };
        run.samples.push(record);
        rec.write(record);
    };

    const timer = setInterval(sample, 1000);
    sample();
    try {
        while (run.workers.length < requested && !run.fatal) {
            if ((now() - buildStart) / 1000 > flags.createLimitS) {
                recordFailure(
                    run,
                    "create_timeout",
                    `stage ${stageTag} built ${run.workers.length} of ${requested} matches in ` +
                        `>${flags.createLimitS} s (--create-limit-s)`,
                    { abort: true },
                );
                break;
            }
            const index = run.workers.length;
            const worker = new MatchWorker({ index, flags, run, rec });
            run.workers.push(worker);
            const buildStartedAt = now();
            try {
                await worker.build();
            } catch (error) {
                worker.fail("build", String(error.message ?? error));
                worker.dead = true;
            } finally {
                worker.buildMs = now() - buildStartedAt;
            }
            if (!worker.dead) run.active += 1;
            if (run.guards.some((guard) => guard.kind === "max_conn_per_ip" && guard.stage_index === stageIndex)) {
                break;
            }
            if (run.fatal) break;
            await sleep(flags.staggerMs);
        }

        const liveAtStart = liveWorkers(run).length;
        achieved = liveAtStart;
        buildSeconds = (now() - buildStart) / 1000;
        const connectionGuard = run.guards.some(
            (guard) => guard.kind === "max_conn_per_ip" && guard.stage_index === stageIndex,
        );
        if (liveAtStart < requested && !connectionGuard && !run.fatal) {
            recordFailure(
                run,
                "stage_incomplete",
                `stage ${stageTag} built ${liveAtStart} of ${requested} matches`,
            );
        }

        phase.name = "warm";
        phase.warmUntil = now() + flags.warm * 1000;
        phase.holdFrom = phase.warmUntil;
        warmStartWall = new Date();
        holdStartWall = new Date(Date.now() + flags.warm * 1000);
        const holdUntil = phase.warmUntil + flags.hold * 1000;
        const finishTarget = flags.finishAfter > 0 ? run.finished + flags.finishAfter : 0;

        while (!run.fatal && now() < holdUntil && (finishTarget === 0 || run.finished < finishTarget)) {
            if (now() >= phase.warmUntil) phase.name = "hold";
            for (const worker of run.workers) {
                if (!worker.inMatch || worker.matchStartedAt === 0) continue;
                if (worker.stallReported) continue;
                if (now() - worker.matchStartedAt <= flags.matchTimeout * 1000) continue;
                worker.stallReported = true;
                run.stalls += 1;
                recordFailure(
                    run,
                    "stall",
                    `match ${worker.index + 1} ran longer than --match-timeout=${flags.matchTimeout}s`,
                    { match: worker.index + 1 },
                );
                rec.write({
                    type: "stall",
                    stage_index: stageIndex,
                    match_index: worker.index + 1,
                    match_started_ms_ago: Math.round(now() - worker.matchStartedAt),
                    detail: `a started match is older than --match-timeout=${flags.matchTimeout}s`,
                });
                if (flags.verbose) stderrLine(`match ${worker.index + 1}: stall watchdog fired`);
            }
            await sleep(Math.min(500, Math.max(50, holdUntil - now())));
        }
    } finally {
        clearInterval(timer);
    }
    sample();

    const metricsCreate = readStageMetrics(server.logPath ?? null, buildStartWall, warmStartWall);
    const metrics = readStageMetrics(server.logPath ?? null, holdStartWall, new Date());
    const endCounters = countersOf(run.workers);
    const createEndSample = run.samples.filter((sample) => sample.stage_index === stageIndex).at(-1) ?? null;
    const buildTimes = run.workers
        .filter((worker) => worker.buildMs > 0)
        .map((worker) => Math.round(worker.buildMs))
        .sort((a, b) => a - b);
    const buildQuantile = (percent) =>
        buildTimes.length === 0 ? null : buildTimes[Math.min(buildTimes.length - 1, Math.floor((percent / 100) * buildTimes.length))];
    const summary = summariseStage({
        flags,
        run,
        stageIndex,
        stageTag,
        requested,
        achieved,
        metrics,
        metricsCreate,
        createMaxSampleGapMs,
        createRssMb: createEndSample?.hwm_mb ?? null,
        buildLatency: {
            longest_ms: buildTimes.length === 0 ? null : buildTimes.at(-1),
            p50_ms: buildQuantile(50),
            p99_ms: buildQuantile(99),
        },
        startCounters,
        endCounters,
        stallsAtStart,
        disconnectsAtStart,
        refusedAtStart,
        actionRefusalsAtStart,
        buildS: buildSeconds,
        stageS: (now() - buildStart) / 1000,
        holdFrom: phase.holdFrom,
        holdTo: now(),
        holdFromWall: holdStartWall,
    });
    return summary;
}

function summariseStage({
    flags,
    run,
    stageIndex,
    stageTag,
    requested,
    achieved,
    metrics,
    metricsCreate,
    createMaxSampleGapMs,
    createRssMb,
    buildLatency,
    startCounters,
    endCounters,
    stallsAtStart,
    disconnectsAtStart,
    refusedAtStart,
    actionRefusalsAtStart,
    buildS,
    stageS,
    holdFrom,
    holdTo,
    holdFromWall,
}) {
    const samples = run.samples.filter((sample) => sample.stage_index === stageIndex);
    const hold = samples.filter((sample) => sample.phase === "hold");
    const pick = hold.length > 0 ? hold : samples;
    const peak = (field) => {
        const values = pick.map((s) => s[field]).filter((value) => value !== null && value !== undefined);
        return values.length === 0 ? 0 : Math.max(...values);
    };
    const mean = (field) =>
        pick.length === 0
            ? 0
            : pick.reduce((total, s) => total + (s[field] ?? 0), 0) / pick.length;
    // CPU of the hold from the tick counters across the whole window: a 1 %
    // step per sample does not average to a mean of one decimal.
    const ticks = hold.filter((sample) => sample.cpu_ticks !== null);
    let cpuAvg = 0;
    if (ticks.length >= 2) {
        const first = ticks[0];
        const last = ticks[ticks.length - 1];
        const dtS = (last.at_ms - first.at_ms) / 1000;
        if (dtS > 0) cpuAvg = ((last.cpu_ticks - first.cpu_ticks) / CLK_TCK / dtS) * 100;
    }
    const counters = diffCounters(startCounters, endCounters);
    const matches = achieved;
    const label = `${matches}x${flags.seats}`;
    const stoppedByGuard = run.guards.some(
        (guard) => guard.kind === "max_conn_per_ip" && guard.stage_index === stageIndex,
    );
    const guards = guardCounts(run.guards, stageIndex);
    const disconnects = run.disconnects - disconnectsAtStart;
    const refused = run.guardRefused - refusedAtStart;

    const summary = {
        type: "summary",
        stage_index: stageIndex,
        stage: label,
        stage_tag: stageTag,
        requested_matches: requested,
        matches,
        live_at_end: liveWorkers(run).length,
        seats: flags.seats,
        warm_s: flags.warm,
        hold_s: flags.hold,
        build_s: round1(buildS),
        stage_s: round1(stageS),
        stage_window: { hold_from_ms: Math.round(holdFrom), hold_to_ms: Math.round(holdTo) },
        hold_samples: hold.length,
        host_draws: counters.host_draws,
        host_keeps: counters.host_keeps,
        host_passes: counters.host_passes,
        restarts: counters.restarts,
        rss_mb_peak: samples.length === 0 ? 0 : round1(Math.max(...samples.map((s) => s.hwm_mb ?? 0))),
        rss_mb_sampled_peak: peak("rss_mb"),
        rss_mb_idle: run.baselineRssMb ?? null,
        cpu_pct_peak: peak("cpu_pct"),
        cpu_pct_avg: round1(cpuAvg),
        frames: counters.frames,
        bytes: counters.bytes,
        frames_per_s_peak: peak("frames_per_s"),
        bytes_per_s_peak: peak("bytes_per_s"),
        frames_per_live_client: matches === 0 ? 0 : Math.round(counters.frames / matches),
        mb_per_live_client: matches === 0 ? 0 : round2(counters.bytes / 1048576 / matches),
        max_gap_ms: Math.round(run.stageMaxGapMs),
        matches_finished: counters.matches_finished,
        stalls: run.stalls - stallsAtStart,
        disconnects,
        guard_refused: refused,
        action_refusals: run.actionRefusals - actionRefusalsAtStart,
        errors: counters.errors,
        guards,
        stopped_by_guard: stoppedByGuard,
        counters: { at_start: startCounters, at_end: endCounters },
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
        window_from_wall: holdFromWall.toISOString(),
        criteria: flags.criteria,
        limits: { server_rss_mb: flags.serverRssLimitMb, create_s: flags.createLimitS },
        driver_rss_mb_peak: samples.length === 0 ? 0 : Math.max(...samples.map((s) => s.driver_rss_mb ?? 0)),
        create: {
            seconds: round1(buildS),
            requested_matches: requested,
            built_matches: matches,
            longest_sample_gap_ms: Math.round(createMaxSampleGapMs),
            longest_build_ms: buildLatency?.longest_ms ?? null,
            build_p50_ms: buildLatency?.p50_ms ?? null,
            build_p99_ms: buildLatency?.p99_ms ?? null,
            rss_mb_high_water: createRssMb,
            metrics: metricsCreate,
            available: metricsCreate.available === true,
            windows: metricsCreate.windows,
            tick_p50_us: metricsCreate.tick?.p50 ?? null,
            tick_p99_us: metricsCreate.tick?.p99 ?? null,
            tick_p99_bound_us: metricsCreate.tick?.p99_bound ?? null,
            tick_max_us: metricsCreate.tick?.max ?? null,
            lag_p99_ms: metricsCreate.lag?.p99 ?? null,
            lag_p99_bound_ms: metricsCreate.lag?.p99_bound ?? null,
            lag_max_ms: metricsCreate.lag?.max ?? null,
            sends_dropped: metricsCreate.sends?.dropped ?? null,
            sends_backpressure: metricsCreate.sends?.backpressure ?? null,
            stall_warn: metricsCreate.stall_warn ?? 0,
        },
    };
    summary.acceptance = acceptanceOf(summary);
    summary.verdict = verdictOf(summary);
    summary.cpu_pct_sample_mean = round1(mean("cpu_pct"));
    return summary;
}

const ACCEPTANCE = [
    { metric: "stall WARN", line: "0 stall WARN", threshold: "== 0" },
    { metric: "dropped sends", line: "0 dropped", threshold: "== 0" },
    { metric: "disconnects", line: "0 disconnects", threshold: "== 0" },
    { metric: "tick p99", line: "tick p99 < 10 ms", threshold: "< 10 ms" },
    { metric: "loop lag p99", line: "lag p99 < 20 ms", threshold: "< 20 ms" },
    { metric: "RSS", line: "RSS <= idle + 32 MB", threshold: "<= idle + 32 MB" },
    { metric: "CPU peak", line: "CPU < 50 % of one core", threshold: "< 50 %" },
];

// The load card's failing list: RSS is a host guard, not a per-process budget,
// and CPU is reported but does not fail a stage on its own.
const LOAD_ACCEPTANCE = [
    { metric: "stall WARN", line: "0 stall WARN", threshold: "== 0" },
    { metric: "dropped sends", line: "0 dropped or backpressured", threshold: "== 0" },
    { metric: "disconnects", line: "0 disconnects", threshold: "== 0" },
    { metric: "tick p99", line: "tick p99 < 10 ms", threshold: "< 10 ms" },
    { metric: "bot-turn p99", line: "bot-turn p99 < 10 ms", threshold: "< 10 ms" },
    { metric: "loop lag p99", line: "lag p99 < 20 ms", threshold: "< 20 ms" },
    { metric: "server RSS", line: "server RSS under the abort limit", threshold: "<= limit" },
    { metric: "create phase", line: "create inside the limit", threshold: "<= limit" },
];

/**
 * One row per acceptance line. A line whose input the server did not export is
 * `n/a`, never a guess; a guard-stopped stage is `n/a` for the whole verdict
 * because it did not run the plan it was asked for. `--criteria=load` swaps in
 * the load card's failing list.
 */
function acceptanceOf(summary) {
    const metrics = summary.metrics ?? {};
    const sends = metrics.sends ?? null;
    const measurable = metrics.available === true;
    const idle = summary.rss_mb_idle ?? null;
    const rssBudget = idle === null ? null : idle + 32;
    const tickBound = summary.tick_p99_bound_us ?? null;
    const lagBound = summary.lag_p99_bound_ms ?? null;
    const botBound = summary.bot_turn_p99_bound_us ?? null;
    const create = summary.create ?? null;
    const rssLimit = summary.limits?.server_rss_mb ?? 0;
    const createLimit = summary.limits?.create_s ?? 0;
    const load = (summary.criteria ?? "design") === "load";
    const value = (name) => {
        switch (name) {
            case "0 stall WARN":
                return measurable ? `${summary.stall_warn} stall WARN` : "n/a (no [Metrics] window)";
            case "0 dropped":
                return sends === null ? "n/a (no send counters)" : `dropped=${sends.dropped}, backpressure=${sends.backpressure}`;
            case "0 dropped or backpressured":
                return sends === null
                    ? "n/a (no send counters)"
                    : `dropped=${sends.dropped}, backpressure=${sends.backpressure}, max_buffered=${sends.max_buffered}`;
            case "0 disconnects":
                return `${summary.disconnects} disconnects, ${summary.guard_refused} guard refusals`;
            case "tick p99 < 10 ms":
                return tickBound === null
                    ? "n/a (no [Metrics] window)"
                    : `${summary.tick_p99_us} µs estimate, le${tickBound} µs bound, max ${summary.tick_max_us}`;
            case "bot-turn p99 < 10 ms":
                return botBound === null
                    ? "n/a (no bot-turn window)"
                    : `${summary.bot_turn_p99_us} µs estimate, le${botBound} µs bound, max ${summary.bot_turn_max_us}`;
            case "lag p99 < 20 ms":
                return lagBound === null
                    ? "n/a (no [Metrics] window)"
                    : `${summary.lag_p99_ms} ms estimate, le${lagBound} ms bound, max ${summary.lag_max_ms} ms`;
            case "RSS <= idle + 32 MB":
                return rssBudget === null
                    ? `${summary.rss_mb_peak} MB peak, idle unknown`
                    : `${summary.rss_mb_peak} MB peak vs ${round1(rssBudget)} MB budget (idle ${idle})`;
            case "server RSS under the abort limit":
                return rssLimit <= 0
                    ? `${summary.rss_mb_peak} MB peak, no limit set`
                    : `${summary.rss_mb_peak} MB peak vs ${rssLimit} MB limit`;
            case "create inside the limit":
                return create === null
                    ? "n/a (no create phase recorded)"
                    : `${create.seconds} s for ${create.built_matches}x${summary.seats}, longest single build ` +
                          `${create.longest_build_ms ?? "?"} ms (p50 ${create.build_p50_ms ?? "?"} / ` +
                          `p99 ${create.build_p99_ms ?? "?"} ms)`;
            case "CPU < 50 % of one core":
                return `${summary.cpu_pct_avg} % avg, ${summary.cpu_pct_peak} % peak`;
            default:
                return "";
        }
    };
    const passed = (name) => {
        switch (name) {
            case "0 stall WARN":
                return measurable ? (summary.stall_warn ?? 0) === 0 : null;
            case "0 dropped":
                return sends === null ? null : sends.dropped === 0;
            case "0 dropped or backpressured":
                return sends === null ? null : sends.dropped === 0 && sends.backpressure === 0;
            case "0 disconnects":
                return (summary.disconnects ?? 0) === 0;
            case "tick p99 < 10 ms":
                return tickBound === null ? null : tickBound <= 10000;
            case "bot-turn p99 < 10 ms":
                return botBound === null ? null : botBound <= 10000;
            case "lag p99 < 20 ms":
                return lagBound === null ? null : lagBound <= 20;
            case "RSS <= idle + 32 MB":
                return rssBudget === null ? null : summary.rss_mb_peak <= rssBudget;
            case "server RSS under the abort limit":
                return rssLimit <= 0 ? null : summary.rss_mb_peak <= rssLimit;
            case "create inside the limit":
                return create === null || createLimit <= 0 ? null : create.seconds <= createLimit;
            case "CPU < 50 % of one core":
                return (summary.cpu_pct_peak ?? 0) < 50;
            default:
                return null;
        }
    };
    const rows = load ? LOAD_ACCEPTANCE : ACCEPTANCE;
    return rows.map(({ metric, line, threshold }) => {
        const pass = passed(line);
        const limit =
            line === "server RSS under the abort limit"
                ? `<= ${rssLimit} MB`
                : line === "create inside the limit"
                  ? `<= ${createLimit} s`
                  : threshold;
        return {
            metric,
            line,
            threshold: limit,
            value: value(line),
            pass,
            verdict: pass === null ? "n/a" : pass ? "PASS" : "FAIL",
        };
    });
}

function verdictOf(summary) {
    if (summary.stopped_by_guard) return "n/a (guard-stopped)";
    if (summary.acceptance.some((row) => row.pass === false)) return "FAIL";
    if (summary.acceptance.some((row) => row.pass === null)) return "PASS (partial)";
    return "PASS";
}

/**
 * Fills the fields a summary written by an older driver may lack, so
 * `--report` renders any JSONL it is handed instead of printing `undefined`.
 */
function normaliseSummary(summary) {
    const out = { ...summary };
    out.requested_matches = summary.requested_matches ?? summary.matches ?? 0;
    out.disconnects = summary.disconnects ?? 0;
    out.guard_refused = summary.guard_refused ?? 0;
    out.action_refusals = summary.action_refusals ?? 0;
    out.guards = summary.guards ?? {};
    out.criteria = summary.criteria ?? "design";
    out.limits = summary.limits ?? { server_rss_mb: 0, create_s: 0 };
    out.create = summary.create ?? null;
    out.driver_rss_mb_peak = summary.driver_rss_mb_peak ?? 0;
    out.metrics = summary.metrics ?? {
        available: false,
        windows: 0,
        window_s: null,
        tick: null,
        bot_turn: null,
        lag: null,
        sends: null,
        kinds: { total: 0, by_kind: {} },
        stall_warn: 0,
    };
    out.frames_per_live_client =
        summary.frames_per_live_client ?? summary.frames_per_client ?? 0;
    out.mb_per_live_client =
        summary.mb_per_live_client ??
        round2((summary.bytes ?? 0) / 1048576 / Math.max(1, summary.matches ?? 1));
    out.acceptance = summary.acceptance ?? acceptanceOf(out);
    out.verdict = summary.verdict ?? verdictOf(out);
    return out;
}

// ---------------------------------------------------------------------------
// Report rendering: stdout after a run, or `--report=FILE` from the JSONL
// ---------------------------------------------------------------------------

function shape(histogram) {
    if (histogram === null || histogram === undefined) return "-";
    return `${histogram.p50} / ${histogram.p99}(le${histogram.p99_bound}) / ${histogram.max}`;
}

function stageLabelOf(summary) {
    const achieved = `${summary.matches}x${summary.seats ?? "?"}`;
    if (summary.matches === summary.requested_matches) return achieved;
    return `${achieved} (${summary.requested_matches} asked)`;
}

function stageTable(summaries) {
    const lines = [];
    lines.push(
        "| stage | matches x seats | RSS MB high-water (idle) | driver RSS MB peak | CPU % avg/peak | create s | frames/s peak | frames/live client | MB/live client | max gap ms | finished | disconnects | guard refusals | guards | verdict |",
    );
    lines.push("|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|");
    for (const summary of summaries) {
        const guards = Object.entries(summary.guards)
            .map(([kind, count]) => `${kind}×${count}`)
            .join(",");
        lines.push(
            `| ${summary.stage} | ${stageLabelOf(summary)} | ${summary.rss_mb_peak} (${summary.rss_mb_idle ?? "?"}) | ` +
                `${summary.driver_rss_mb_peak ?? "?"} | ` +
                `${summary.cpu_pct_avg}/${summary.cpu_pct_peak} | ${summary.create?.seconds ?? summary.build_s ?? "?"} | ` +
                `${summary.frames_per_s_peak} | ` +
                `${summary.frames_per_live_client} | ${summary.mb_per_live_client} | ` +
                `${summary.max_gap_ms} | ${summary.matches_finished} | ${summary.disconnects} | ` +
                `${summary.guard_refused} | ${guards === "" ? "-" : guards} | ${summary.verdict} |`,
        );
    }
    return lines;
}

/** The create phase on its own: a mod scan or a lobby start must not hide in
 * the hold numbers, so its duration, its longest stall and its own windows are
 * a separate table. */
function createTable(summaries) {
    const lines = [];
    lines.push(
        "| stage | matches built | create s | longest single build ms | build p50/p99 ms | driver sample gap ms | RSS MB at end of create | create tick p99(le) µs | create lag p99(le) ms | create dropped/bp | create stall WARN |",
    );
    lines.push("|---|---|---|---|---|---|---|---|---|---|---|");
    for (const summary of summaries) {
        const create = summary.create;
        if (create === undefined || create === null) {
            lines.push(`| ${summary.stage} | - | - | - | - | - | - | - | - | - | - |`);
            continue;
        }
        lines.push(
            `| ${summary.stage} | ${create.built_matches}/${create.requested_matches} | ${create.seconds} | ` +
                `${create.longest_build_ms ?? "?"} | ${create.build_p50_ms ?? "?"}/${create.build_p99_ms ?? "?"} | ` +
                `${create.longest_sample_gap_ms} | ${create.rss_mb_high_water ?? "?"} | ` +
                `${create.tick_p99_us ?? "n/a"}${create.tick_p99_bound_us === null ? "" : `(le${create.tick_p99_bound_us})`} | ` +
                `${create.lag_p99_ms ?? "n/a"}${create.lag_p99_bound_ms === null ? "" : `(le${create.lag_p99_bound_ms})`} | ` +
                `${create.sends_dropped ?? "n/a"}/${create.sends_backpressure ?? "n/a"} | ${create.stall_warn} |`,
        );
    }
    return lines;
}

function volumeTable(summaries) {
    const lines = [];
    lines.push(
        "| stage | host draws | host keeps | host passes | restarts | frames | bytes | frames/s peak | bytes/s peak | stage s | hold samples |",
    );
    lines.push("|---|---|---|---|---|---|---|---|---|---|---|");
    for (const summary of summaries) {
        lines.push(
            `| ${stageLabelOf(summary)} | ${summary.host_draws ?? 0} | ${summary.host_keeps ?? 0} | ` +
                `${summary.host_passes ?? 0} | ${summary.restarts ?? 0} | ${summary.frames ?? 0} | ` +
                `${summary.bytes ?? 0} | ${summary.frames_per_s_peak ?? 0} | ${summary.bytes_per_s_peak ?? 0} | ` +
                `${summary.stage_s ?? summary.build_s ?? "?"} | ${summary.hold_samples ?? "?"} |`,
        );
    }
    return lines;
}

function metricsTable(summaries) {
    const lines = [];
    const withWindows = summaries.filter((summary) => summary.metrics?.available);
    if (withWindows.length === 0) {
        lines.push(
            "tick/lag percentiles: not available (each stage needs at least one [Metrics] window in its hold)",
        );
        return lines;
    }
    lines.push(
        `[Metrics] windows: ${withWindows[0].metrics.window_s} s each, pooled over each stage's hold; ` +
            `the create phase has its own table; ` +
            `tick/bot edges µs [${TICK_EDGES_US.join(",")}], lag edges ms [${LAG_EDGES_MS.join(",")}]; ` +
            `p99(le) is the conservative bucket upper edge`,
    );
    lines.push("");
    lines.push(
        "| stage | windows | tick µs p50/p99(le)/max | bot µs p50/p99(le)/max | lag ms p99(le)/max | sends ok/bp/drop | max buffered | stall WARN |",
    );
    lines.push("|---|---|---|---|---|---|---|---|");
    for (const summary of withWindows) {
        const metrics = summary.metrics;
        lines.push(
            `| ${stageLabelOf(summary)} | ${metrics.windows} | ${shape(metrics.tick)} | ` +
                `${shape(metrics.bot_turn)} | ${shape(metrics.lag)} | ` +
                `${metrics.sends?.ok ?? 0}/${metrics.sends?.backpressure ?? 0}/${metrics.sends?.dropped ?? 0} | ` +
                `${metrics.sends?.max_buffered ?? 0} | ${metrics.stall_warn} |`,
        );
    }
    lines.push("");
    lines.push("| stage | kind | actions | broadcasts | state bytes |");
    lines.push("|---|---|---|---|---|");
    for (const summary of withWindows) {
        const kinds = Object.entries(summary.metrics.kinds?.by_kind ?? {});
        for (const [name, stats] of kinds) {
            lines.push(
                `| ${stageLabelOf(summary)} | ${name} | ${stats.actions} | ${stats.broadcasts} | ${stats.state_bytes} |`,
            );
        }
    }
    return lines;
}

function acceptanceTable(summaries) {
    const lines = [];
    lines.push("| stage | verdict | line | value | threshold | result |");
    lines.push("|---|---|---|---|---|---|");
    for (const summary of summaries) {
        for (const row of summary.acceptance ?? []) {
            lines.push(
                `| ${stageLabelOf(summary)} | ${summary.verdict} | ${row.line} | ${row.value} | ${row.threshold} | ${row.verdict} |`,
            );
        }
    }
    return lines;
}

/**
 * Names the mechanism behind a failed line when the summary shows one: loop
 * CPU, a DB worker stall, broadcast backpressure, memory or a socket. Anything
 * the run cannot show stays unsaid rather than guessed.
 */
function mechanismOf(summary, failed) {
    const sends = summary.metrics?.sends ?? null;
    switch (failed.metric) {
        case "tick p99":
        case "bot-turn p99":
        case "loop lag p99":
            if ((summary.stall_warn ?? 0) > 0) return "DB worker stall (stall WARN in the same window)";
            if (sends !== null && sends.backpressure > 0) return "broadcast backpressure on the hold sockets";
            return (
                `single engine loop: CPU ${summary.cpu_pct_avg} % avg / ${summary.cpu_pct_peak} % peak of one core, ` +
                `tick max ${summary.tick_max_us} µs, bot-turn max ${summary.bot_turn_max_us} µs, ` +
                `no single dominant tick — the loop's own iteration reached ${summary.lag_max_ms} ms`
            );
        case "server RSS":
            return "server memory (RSS passed the abort limit)";
        case "create phase":
            return (
                `creation cost per lobby: ${summary.create?.seconds} s for ` +
                `${summary.create?.built_matches} matches, longest single build ` +
                `${summary.create?.longest_build_ms} ms`
            );
        case "disconnects":
            return "socket (a host socket closed after the upgrade)";
        case "dropped sends":
            return "broadcast buffer (a send was dropped or throttled)";
        default:
            return "mechanism not visible in the summary";
    }
}

function firstLimitLine(summaries, guards) {
    for (const summary of summaries) {
        const failed = (summary.acceptance ?? []).find((row) => row.pass === false);
        if (failed !== undefined) {
            return (
                `first limit: ${summary.stage} ${failed.metric} = ${failed.value} ` +
                `(threshold ${failed.threshold}) — mechanism: ${mechanismOf(summary, failed)}`
            );
        }
    }
    const guard = guards[0];
    if (guard !== undefined) {
        return (
            `first limit: none within the planned stages — the per-IP ${guard.kind} guard stopped the ramp at ` +
            `match ${guard.match} (${guard.detail})`
        );
    }
    return "first limit: none (no acceptance line failed and no guard fired)";
}

function ceilingLine(summaries) {
    const passing = summaries.filter((summary) => summary.verdict.startsWith("PASS"));
    if (passing.length === 0) return "ceiling: none (no stage passed its acceptance lines)";
    const bySeats = new Map();
    for (const summary of passing) {
        const seats = summary.seats ?? "?";
        const previous = bySeats.get(seats);
        if (previous === undefined || (summary.matches ?? 0) >= (previous.matches ?? 0)) {
            bySeats.set(seats, summary);
        }
    }
    const parts = [...bySeats.entries()]
        .sort((a, b) => b[0] - a[0])
        .map(([seats, summary]) => `${summary.matches}x${seats}`);
    return `ceiling: ${parts.join(" and ")}, every measurable acceptance line PASS`;
}

/**
 * One row per stage with every field the load card asks for, both phases
 * side by side. This is the table a handoff quotes.
 */
function phaseTable(summaries) {
    const lines = [];
    lines.push(
        "| stage | matches | seats | create s | longest build ms | hold s | server RSS MB | driver RSS MB | CPU % avg/peak | conns | frames/s peak | wire MB/s peak | tick p50/p99 µs | bot p50/p99 µs | lag p99/max ms | sends ok/drop/bp | stall WARN | disconnects | finished | verdict |",
    );
    lines.push("|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|");
    for (const summary of summaries) {
        const metrics = summary.metrics ?? {};
        const create = summary.create ?? {};
        lines.push(
            `| ${stageLabelOf(summary)} | ${summary.matches} | ${summary.seats ?? "?"} | ` +
                `${create.seconds ?? summary.build_s ?? "?"} | ${create.longest_build_ms ?? "?"} | ` +
                `${summary.hold_s ?? "?"} | ${summary.rss_mb_peak} | ${summary.driver_rss_mb_peak ?? "?"} | ` +
                `${summary.cpu_pct_avg}/${summary.cpu_pct_peak} | ${summary.matches} | ${summary.frames_per_s_peak} | ` +
                `${round2((summary.bytes_per_s_peak ?? 0) / 1048576)} | ` +
                `${metrics.tick?.p50 ?? "n/a"}/${metrics.tick?.p99 ?? "n/a"} | ` +
                `${metrics.bot_turn?.p50 ?? "n/a"}/${metrics.bot_turn?.p99 ?? "n/a"} | ` +
                `${summary.lag_p99_ms ?? "n/a"}/${summary.lag_max_ms ?? "n/a"} | ` +
                `${metrics.sends?.ok ?? 0}/${metrics.sends?.dropped ?? 0}/${metrics.sends?.backpressure ?? 0} | ` +
                `${summary.stall_warn} | ${summary.disconnects} | ${summary.matches_finished} | ${summary.verdict} |`,
        );
    }
    return lines;
}

function reportFromSummaries(summaries, guards) {
    const rows = summaries.map(normaliseSummary);
    const lines = [];
    lines.push("Phases, per stage (create and hold side by side):");
    lines.push("");
    lines.push(...phaseTable(rows));
    lines.push("");
    lines.push(...stageTable(rows));
    lines.push("");
    lines.push("Create phase, per stage (the build, before any warm-up):");
    lines.push("");
    lines.push(...createTable(rows));
    lines.push("");
    lines.push(...volumeTable(rows));
    lines.push("");
    lines.push(...metricsTable(rows));
    lines.push("");
    const criteria = rows[0]?.criteria === "load" ? "load card" : "design 2.5";
    lines.push(`Acceptance, per stage (${criteria}):`);
    lines.push("");
    lines.push(...acceptanceTable(rows));
    lines.push("");
    lines.push(firstLimitLine(rows, guards));
    lines.push(ceilingLine(rows));
    return lines;
}

function printRunReport(summaries, run) {
    const lines = reportFromSummaries(summaries, run.guards);
    lines.push("");
    if (run.guards.length === 0) {
        lines.push("guards: none fired");
    } else {
        lines.push(
            `guards: ${[...new Set(run.guards.map((guard) => guard.kind))].join(", ")} — a guard is a server limit, not measured capacity`,
        );
        for (const guard of run.guards.slice(0, 10)) {
            lines.push(
                `  ${guard.kind} at match ${guard.match} of stage ${guard.stage_index} (${guard.matches} active, ${guard.seats} seats) — ${guard.detail}`,
            );
        }
    }
    const failures = failureSummary(run);
    lines.push(
        `exit: ${exitCodeOf(run, summaries.some((summary) => summary.stopped_by_guard))}` +
            (Object.keys(failures).length === 0 ? " (clean)" : ` (failures: ${JSON.stringify(failures)})`),
    );
    process.stdout.write(`${lines.join("\n")}\n`);
}

function loadJsonl(files) {
    const records = [];
    for (const file of files) {
        const text = fs.readFileSync(file, "utf8").trim();
        if (text.length === 0) continue;
        for (const line of text.split("\n")) records.push(JSON.parse(line));
    }
    return records;
}

/** Full markdown document from a JSONL run, so a doc never drifts by hand. */
function printReport(files) {
    const records = loadJsonl(files);
    const configs = records.filter((record) => record.type === "config");
    const config = configs[0];
    const summaries = records.filter((record) => record.type === "summary").map(normaliseSummary);
    const finals = records.filter((record) => record.type === "final");
    const guards = finals.flatMap((record) => record.guards ?? []);
    const out = [];
    out.push(`# Load ramp — ${config?.started_at?.slice(0, 10) ?? "date not recorded"}`);
    out.push("");
    out.push("Generated by `node tests/load/ramp.mjs --report` from the JSONL named below;");
    out.push("the tables reproduce that file exactly, and no cell is typed by hand.");
    out.push("");
    out.push("```");
    for (const [index, entry] of configs.entries()) {
        if (index > 0) out.push("");
        out.push(`command:   node tests/load/ramp.mjs ${entry.argv ?? "(not recorded)"}`);
        out.push(`driver:    ${entry.driver_commit ?? "unknown"} (git rev-parse --short HEAD at run start)`);
        out.push(`node:      ${entry.node ?? "not recorded"}`);
        out.push(`started:   ${entry.started_at ?? "not recorded"}`);
        out.push(
            `seats:     ${entry.seats ?? "?"}, warm ${entry.warm_s ?? "?"} s, hold ${entry.hold_s ?? "?"} s, ` +
                `stages ${(entry.stages ?? []).join(",") || "single"}`,
        );
        out.push(`server:    ${entry.url ?? "?"} pid ${entry.pid ?? "?"}, UNI_TICK_METRICS=1`);
    }
    out.push(`jsonl:     ${files.join(", ")}`);
    out.push("```");
    out.push("");
    out.push(
        "The driver starts its own `uni_server` from a scratch folder (symlinked `avatar`, `mods`,",
    );
    out.push(
        "`contract`, `scenes`, `public`; temp DB; free port; no `.env`), kills only that PID's",
    );
    out.push("process group, and removes the folder on a clean exit.");
    out.push("");
    out.push("## Stages");
    out.push("");
    out.push(...phaseTable(summaries));
    out.push("");
    out.push(...stageTable(summaries));
    out.push("");
    out.push("### Create phase");
    out.push("");
    out.push(...createTable(summaries));
    out.push("");
    out.push("### Hold phase");
    out.push("");
    out.push(...volumeTable(summaries));
    out.push("");
    out.push(...metricsTable(summaries));
    out.push("");
    out.push("## Acceptance");
    out.push("");
    out.push(...acceptanceTable(summaries));
    out.push("");
    out.push(firstLimitLine(summaries, guards));
    out.push(ceilingLine(summaries));
    out.push("");
    out.push("## Guards and exit");
    out.push("");
    if (guards.length === 0) {
        out.push("- no guard fired");
    } else {
        for (const guard of guards) {
            out.push(
                `- \`${guard.kind}\` at match ${guard.match} of stage ${guard.stage_tag ?? `index ${guard.stage_index}`} ` +
                    `(${guard.matches} active, ${guard.seats} seats) — ${guard.detail}`,
            );
        }
    }
    for (const final of finals) {
        const causes = final.exit?.causes ?? final.failure_causes ?? {};
        const causeText =
            Object.keys(causes).length === 0 ? "clean" : `failures: ${JSON.stringify(causes)}`;
        out.push(
            `- exit: ${final.exit?.code ?? "not recorded"} (${causeText})` +
                (final.action_refusals === undefined ? "" : `, action refusals: ${final.action_refusals}`),
        );
        out.push(
            `- server log: ${final.server_log_metrics === undefined ? "not recorded" : JSON.stringify(final.server_log_metrics)}`,
        );
    }
    out.push("");
    process.stdout.write(`${out.join("\n")}\n`);
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

/** Handle the signal handlers and the final cleanup share. */
const active = { server: null, run: null, rec: null };

function cleanup({ keepScratch = false } = {}) {
    const run = active.run;
    if (run !== null) {
        run.shuttingDown = true;
        for (const worker of run.workers) worker.close();
    }
    const server = active.server;
    if (server !== null) {
        stopServer(server);
        if (keepScratch) {
            stderrLine(`server: kept the scratch folder for evidence: ${server.scratch} (log ${server.logPath})`);
        } else {
            removeScratch(server);
        }
    }
}

/**
 * Installed before the server is spawned: a signal during the start wait must
 * kill the child and remove the scratch folder, never orphan it.
 */
function installSignalHandlers() {
    for (const [signal, code] of [
        ["SIGINT", 130],
        ["SIGTERM", 143],
        ["SIGHUP", 129],
    ]) {
        process.on(signal, () => {
            if (active.run !== null) active.run.shuttingDown = true;
            stderrLine(`interrupted: ${signal}`);
            active.rec?.write({ type: "interrupted", signal });
            cleanup({ keepScratch: false });
            process.exit(code);
        });
    }
    process.on("uncaughtException", (error) => {
        stderrLine(`error: ${error?.stack ?? error}`);
        active.rec?.write({ type: "driver_error", detail: String(error?.message ?? error) });
        cleanup({ keepScratch: true });
        process.exit(EXIT.driverError);
    });
    process.on("unhandledRejection", (error) => {
        stderrLine(`error: ${error?.stack ?? error}`);
        active.rec?.write({ type: "driver_error", detail: String(error?.message ?? error) });
        cleanup({ keepScratch: true });
        process.exit(EXIT.driverError);
    });
}

async function main() {
    const flags = parseArgs(process.argv.slice(2));
    if (flags.help) {
        process.stdout.write(`${USAGE}\n`);
        return EXIT.ok;
    }
    applyGuardFlags(flags);
    if (flags.report !== undefined) {
        printReport(flags.report);
        return EXIT.ok;
    }
    if (flags.dryRun) {
        printDryRun(flags);
        return EXIT.ok;
    }

    installSignalHandlers();
    const rec = new Recorder(flags.json);
    active.rec = rec;

    let server = null;
    let url = flags.baseUrl;
    let host = "127.0.0.1";
    let port;
    let insecure = true;
    if (url === undefined) {
        server = await startServer(flags);
        url = server.url;
        host = server.host;
        port = server.port;
    } else {
        const parsed = new URL(url);
        host = parsed.hostname;
        port = Number(parsed.port || (parsed.protocol === "https:" ? 443 : 80));
        insecure = isLoopbackHost(host);
        if (!insecure) {
            // The scratch certificate is self-signed: never disable verification
            // for a host that is not this machine.
            stderrLine(`tls: ${host} is not loopback, certificate verification stays on`);
        }
        if (flags.pid === undefined) {
            throw new Error("--base-url needs --pid so the driver samples the right process");
        }
    }
    const pid = flags.pid ?? server.pid;

    const run = newRun(flags, url, port, host, insecure);
    active.run = run;
    const baseline = readProcSample(pid);
    run.baselineRssMb = baseline === null || baseline.rssKb === null ? null : round1(baseline.rssKb / 1024);
    rec.write({
        type: "config",
        seats: flags.seats,
        matches: flags.matches,
        stages: flags.stageMatches.length > 0 ? flags.stageMatches : flags.stages,
        stage_matches: flags.stageMatches,
        stop_on_stage_fail: flags.stopOnStageFail === true,
        criteria: flags.criteria,
        warm_s: flags.warm,
        hold_s: flags.hold,
        seed: flags.seed,
        guards: GUARDS,
        connect_rate: flags.connectRate,
        stagger_ms: flags.staggerMs,
        server_env: flags.serverEnv,
        server_rss_limit_mb: flags.serverRssLimitMb,
        driver_rss_limit_mb: flags.driverRssLimitMb,
        create_limit_s: flags.createLimitS,
        pid,
        url,
        node: process.version,
        driver_commit: driverCommit(repoRoot()),
        started_at: new Date().toISOString(),
        argv: process.argv.slice(2).join(" "),
        metrics_env: "UNI_TICK_METRICS=1",
    });

    const stages = flags.stageMatches.length > 0 ? flags.stageMatches : flags.stages.length > 0 ? flags.stages : [flags.matches];
    const summaries = [];
    let abortedOnGuard = false;
    let stoppedAtStage = null;
    let code = EXIT.ok;

    try {
        for (const [stageIndex, stage] of stages.entries()) {
            if (run.fatal) break;
            stderrLine(`stage ${stage}x${flags.seats}: adding matches up to ${stage}`);
            const summary = await runStage({
                flags,
                run,
                rec,
                server: { pid, logPath: server?.logPath ?? null },
                requested: stage,
                stageIndex,
            });
            summaries.push(summary);
            rec.write(summary);
            stderrLine(
                `stage ${summary.stage}: ${summary.matches} matches, RSS ${summary.rss_mb_peak} MB, ` +
                    `CPU ${summary.cpu_pct_avg}% avg / ${summary.cpu_pct_peak}% peak, ` +
                    `${summary.frames_per_s_peak} frames/s, max gap ${summary.max_gap_ms} ms, ${summary.verdict}`,
            );
            if (summary.stopped_by_guard) {
                stderrLine("stopping the ramp: the per-IP connection guard, not capacity");
                abortedOnGuard = true;
                break;
            }
            const failedLine = (summary.acceptance ?? []).find((row) => row.pass === false);
            if (flags.stopOnStageFail === true && failedLine !== undefined) {
                stderrLine(
                    `stopping the ramp at ${summary.stage}: ${failedLine.line} failed (${failedLine.value})`,
                );
                stoppedAtStage = summary.stage;
                break;
            }
        }
    } finally {
        const metric =
            server === null
                ? { windows: 0, tick_metric: false, lag_metric: false, stall_warn: 0, error_lines: 0, warn_lines: 0 }
                : logMetricState(server.logPath);
        code = exitCodeOf(run, abortedOnGuard);
        const final = {
            type: "final",
            stages: summaries.map((summary) => summary.stage),
            requested_stages: stages,
            guards: run.guards,
            guard_labels: [...new Set(run.guards.map((guard) => guard.kind))],
            aborted_on_guard: abortedOnGuard,
            stopped_at_stage: stoppedAtStage,
            connect_pacer:
                run.connectBucket === null
                    ? null
                    : {
                          capacity: flags.connectRate,
                          rate: flags.connectRate,
                          waits: run.connectBucket.waits,
                          total_wait_ms: Math.round(run.connectBucket.totalWaitMs),
                      },
            first_limit: run.guards.length === 0 ? null : run.guards[0].kind,
            auth_pacer: {
                capacity: PACED.authBurst,
                rate: PACED.authRps,
                waits: run.authBucket.waits,
                total_wait_ms: Math.round(run.authBucket.totalWaitMs),
            },
            ws_pacer: {
                capacity: PACED.wsBurst,
                rate: PACED.wsRps,
                waits: run.wsBucket.waits,
                total_wait_ms: Math.round(run.wsBucket.totalWaitMs),
            },
            server_log_metrics: metric,
            failures: run.failures,
            failure_causes: failureSummary(run),
            action_refusals: run.actionRefusals,
            sample_failures: run.sampleFailures,
            exit: { code, causes: failureSummary(run) },
        };
        rec.write(final);
        printRunReport(summaries, run);
        process.stdout.write(
            `server log: ${server === null ? "(attached, not owned)" : server.logPath}\n` +
                `jsonl: ${flags.json ?? "(not written)"}\n`,
        );
        cleanup({ keepScratch: code === EXIT.harnessFailure || code === EXIT.driverError });
    }
    return code;
}

main()
    .then((code) => process.exit(code))
    .catch((error) => {
        stderrLine(`error: ${error.message ?? error}`);
        cleanup({ keepScratch: true });
        process.exit(EXIT.driverError);
    });
