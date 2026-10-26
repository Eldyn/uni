/**
 * @file modSounds.ts
 * @brief The match-only registry of mod sound cues: fetch, verify, decode and
 *        hold the bytes of the active `defs` packet.
 *
 * The client never trusts a mod URL. The URL comes from `defs`, it must be a
 * same-origin http(s) URL, the bytes must match the full SHA-256, and only then
 * does the layer build a Blob with the defs-declared MIME type and hand its
 * object URL to Howler. A mismatch marks the cue failed and plays silence; the
 * layer never falls back to a core sound.
 */

import { isAllowedAssetUrl, verifyAssetBytes } from "$components/game/three/assetTrust";
import type { SfxDef } from "$data/audioCatalogs";

export type ModSoundCodec = "aac" | "opus";
export type ModSoundChannel = "ui" | "board";

export interface ModSoundTake {
	url: string;
	/** Full SHA-256, 64 lowercase hex. */
	hash: string;
	codec: ModSoundCodec;
	bytes: number;
	duration_ms: number;
}

export interface ModSoundCue {
	id: string;
	takes: ModSoundTake[];
	gain: number;
	pitch_range: [number, number];
	channel: ModSoundChannel;
	cooldown_ms: number;
	max_concurrent: number;
	priority: number;
}

export interface ModSoundsDeps {
	fetchBytes: (url: string, signal?: AbortSignal) => Promise<ArrayBuffer>;
	/** Decode for the post-fetch duration/channel check. */
	decode?: (bytes: ArrayBuffer) => Promise<{ durationMs: number; channels: number }>;
	createObjectUrl?: (blob: Blob) => string;
	revokeObjectUrl?: (url: string) => void;
	canPlayType?: (type: string) => string;
	origin?: () => string;
	report?: { warn: (...args: unknown[]) => void; error: (...args: unknown[]) => void };
	onChange?: () => void;
	/** Called with the blob URL of a held sound that leaves the registry, so a
	 *  player can drop the decoded Howl that still points at it. */
	onEvict?: (url: string) => void;
	now?: () => number;
}

interface HeldSound {
	url: string;
	/** The cue that holds the blob; a pin on it keeps the blob alive. */
	cueId: string;
	format: string[];
	codec: ModSoundCodec;
	compressedBytes: number;
	decodedBytes: number;
	lastUsed: number;
}

type CueState =
	| { status: "idle" }
	| { status: "loading" }
	| { status: "ready"; held: HeldSound }
	| { status: "failed" };

const MOD_ID = /^[a-z0-9_]+$/;
const CUE_ID = /^[a-z0-9_]{1,32}$/;
const FULL_HASH = /^[0-9a-f]{64}$/;
const AAC_MIME = 'audio/mp4; codecs="mp4a.40.2"';
const AAC_TYPE = "audio/mp4";
const OPUS_TYPE = "audio/ogg";
const AAC_FORMAT = "m4a";
const OPUS_FORMAT = "ogg";

// INFO: mirrors include/match/modload/sound_definition_keys.hpp.
const MAX_TAKES = 4;
const MAX_FILE_BYTES = 512 * 1024;
const MAX_DURATION_MS = 30_000;
const MAX_COMPRESSED_HELD = 3 * 1024 * 1024;
const MAX_DECODED_HELD = 8 * 1024 * 1024;
const DECODED_BYTES_PER_SECOND = 192_000;
const DECODE_DURATION_TOLERANCE_MS = 75;
const MIN_EVICTION_AGE_MS = 10_000;

function isRecord(value: unknown): value is Record<string, unknown> {
	return typeof value === "object" && value !== null && !Array.isArray(value);
}

function finiteNumber(value: unknown, fallback: number): number {
	return typeof value === "number" && Number.isFinite(value) ? value : fallback;
}

async function defaultDecode(
	bytes: ArrayBuffer
): Promise<{ durationMs: number; channels: number }> {
	const Ctor = globalThis.AudioContext;
	if (!Ctor) throw new Error("no AudioContext decoder");
	const context = new Ctor();
	try {
		const buffer = await context.decodeAudioData(bytes.slice(0));
		return { durationMs: buffer.duration * 1000, channels: buffer.numberOfChannels };
	} finally {
		void context.close();
	}
}

export class ModSounds {
	#deps: ModSoundsDeps;
	#cues = new Map<string, ModSoundCue>();
	#states = new Map<string, CueState>();
	#held = new Map<string, HeldSound>();
	#logged = new Set<string>();
	#pins = new Map<string, number>();
	/** Cache key of the installed registry, or null when none was given. */
	#cacheKey: string | null = null;
	#generation = 0;
	/** Aborts the fetches of the current generation; replaced on clear. */
	#aborts = new AbortController();

	constructor(deps: ModSoundsDeps) {
		this.#deps = deps;
	}

	get #report() {
		return this.#deps.report ?? { warn: console.warn, error: console.error };
	}

	get #now(): number {
		return this.#deps.now?.() ?? Date.now();
	}

	/**
	 * @brief Reads `mods[].sounds` of a `defs` packet. Replaces the previous
	 *        registry, unless the same `cacheKey` arrives again while a
	 *        registry is installed: the decodable blobs are already right.
	 */
	ingestDefs(payload: unknown, cacheKey?: string | null): void {
		if (
			cacheKey !== undefined &&
			cacheKey !== null &&
			cacheKey === this.#cacheKey &&
			this.#cues.size > 0
		) {
			return;
		}
		this.clear();
		this.#cacheKey = cacheKey ?? null;
		if (!isRecord(payload) || !Array.isArray(payload.mods)) return;
		for (const rawMod of payload.mods) {
			if (!isRecord(rawMod) || typeof rawMod.id !== "string") continue;
			if (!MOD_ID.test(rawMod.id) || !Array.isArray(rawMod.sounds)) continue;
			for (const raw of rawMod.sounds) {
				const cue = this.#acceptCue(rawMod.id, raw);
				if (cue !== null) this.#cues.set(cue.id, cue);
			}
		}
		this.#deps.onChange?.();
	}

	#acceptCue(modId: string, raw: unknown): ModSoundCue | null {
		if (!isRecord(raw) || typeof raw.id !== "string") return null;
		const separator = raw.id.indexOf(":");
		if (separator <= 0) return null;
		const owner = raw.id.slice(0, separator);
		const local = raw.id.slice(separator + 1);
		// D11: a cue is only ever owned by the listing mod, and a dotted or
		// foreign id can never become a core id.
		if (owner !== modId || !MOD_ID.test(owner) || !CUE_ID.test(local)) {
			this.#logOnce(
				`id:${raw.id}`,
				"error",
				`Sound "${raw.id}" is ignored: its id is not owned by "${modId}".`
			);
			return null;
		}
		if (!Array.isArray(raw.takes) || raw.takes.length === 0 || raw.takes.length > MAX_TAKES) {
			return null;
		}
		const takes: ModSoundTake[] = [];
		for (const take of raw.takes) {
			const accepted = this.#acceptTake(take);
			if (accepted !== null) takes.push(accepted);
		}
		if (takes.length === 0) return null;
		const range = raw.pitch_range;
		if (!Array.isArray(range) || range.length !== 2) return null;
		const pitchMin = finiteNumber(range[0], NaN);
		const pitchMax = finiteNumber(range[1], NaN);
		if (!(pitchMin >= 0.5 && pitchMax <= 2 && pitchMin <= pitchMax)) return null;
		return {
			id: raw.id,
			takes,
			gain: finiteNumber(raw.gain, 1),
			pitch_range: [pitchMin, pitchMax],
			channel: raw.channel === "ui" ? "ui" : "board",
			cooldown_ms: finiteNumber(raw.cooldown_ms, 0),
			max_concurrent: finiteNumber(raw.max_concurrent, 4),
			priority: finiteNumber(raw.priority, 5)
		};
	}

	#acceptTake(raw: unknown): ModSoundTake | null {
		if (!isRecord(raw)) return null;
		const { url, hash, codec, bytes, duration_ms } = raw;
		if (typeof url !== "string" || !isAllowedAssetUrl(url, this.#origin)) {
			this.#logOnce(
				`url:${String(url)}`,
				"error",
				"A mod sound take is ignored: its URL is not same-origin."
			);
			return null;
		}
		if (typeof hash !== "string" || !FULL_HASH.test(hash)) return null;
		if (codec !== "aac" && codec !== "opus") return null;
		if (typeof bytes !== "number" || !(bytes > 0) || bytes > MAX_FILE_BYTES) return null;
		if (typeof duration_ms !== "number" || !(duration_ms > 0) || duration_ms > MAX_DURATION_MS) {
			return null;
		}
		return { url, hash, codec, bytes, duration_ms };
	}

	get #origin(): string {
		return this.#deps.origin?.() ?? globalThis.location?.origin ?? "";
	}

	/** True when the cue belongs to the active `defs`. */
	has(id: string): boolean {
		return this.#cues.has(id);
	}

	/**
	 * @brief Holds the blob of a playing cue against eviction. Pins nest, so
	 *        every `pin` needs its own `unpin`.
	 */
	pin(id: string): void {
		this.#pins.set(id, (this.#pins.get(id) ?? 0) + 1);
	}

	/** Releases one pin of the cue; the last one makes it evictable again. */
	unpin(id: string): void {
		const count = this.#pins.get(id);
		if (count === undefined) return;
		if (count <= 1) this.#pins.delete(id);
		else this.#pins.set(id, count - 1);
	}

	#isPinned(id: string): boolean {
		return (this.#pins.get(id) ?? 0) > 0;
	}

	/** The validated cue listing, if the active `defs` declares it. */
	cue(id: string): ModSoundCue | undefined {
		return this.#cues.get(id);
	}

	/**
	 * @brief The runtime definition of a loaded cue, or undefined while its
	 *        bytes are not ready. Loaded by `load`.
	 */
	definitionFor(id: string): SfxDef | undefined {
		const cue = this.#cues.get(id);
		const state = this.#states.get(id);
		if (cue === undefined || state?.status !== "ready") return undefined;
		state.held.lastUsed = this.#now;
		return {
			id,
			variants: [state.held.url],
			pitchRange: cue.pitch_range,
			volume: cue.gain,
			maxConcurrent: cue.max_concurrent,
			minIntervalMs: cue.cooldown_ms,
			format: state.held.format,
			priority: cue.priority
		};
	}

	/** True once the cue failed and must stay silent for this generation. */
	failed(id: string): boolean {
		return this.#states.get(id)?.status === "failed";
	}

	/**
	 * @brief Start loading the cue if it is idle. Never plays. Returns true when
	 *        a definition is already available.
	 */
	load(id: string): boolean {
		const cue = this.#cues.get(id);
		if (cue === undefined) return false;
		const state = this.#states.get(id);
		if (state?.status === "ready") return true;
		if (state !== undefined) return false;
		this.#states.set(id, { status: "loading" });
		void this.#load(cue);
		return false;
	}

	/** Prefetches up to `limit` cues, never above `byteCap` compressed bytes. */
	async prefetch(ids: Iterable<string>, limit = 16, byteCap = 1024 * 1024): Promise<void> {
		let count = 0;
		let bytes = 0;
		const loads: Promise<void>[] = [];
		for (const id of ids) {
			const cue = this.#cues.get(id);
			if (cue === undefined || count >= limit) continue;
			const size = Math.min(...cue.takes.map((take) => take.bytes));
			if (bytes + size > byteCap) continue;
			bytes += size;
			count += 1;
			if (this.#states.has(id)) continue;
			this.#states.set(id, { status: "loading" });
			loads.push(this.#load(cue));
		}
		await Promise.all(loads);
	}

	async #load(cue: ModSoundCue): Promise<void> {
		const generation = this.#generation;
		const signal = this.#aborts.signal;
		const take = this.#pickTake(cue);
		if (take === null) {
			this.#fail(cue.id, generation, "no take of a codec this engine decodes");
			return;
		}
		let held: HeldSound | null = null;
		try {
			const bytes = await this.#deps.fetchBytes(take.url, signal);
			if (!(await verifyAssetBytes(bytes, take.hash))) {
				this.#fail(cue.id, generation, "the bytes do not match the hash of the defs");
				return;
			}
			if (bytes.byteLength !== take.bytes) {
				this.#fail(
					cue.id,
					generation,
					`size ${bytes.byteLength} differs from the listed ${take.bytes}`
				);
				return;
			}
			const decode = this.#deps.decode ?? defaultDecode;
			const decoded = await decode(bytes);
			if (
				Math.abs(decoded.durationMs - take.duration_ms) > DECODE_DURATION_TOLERANCE_MS ||
				decoded.channels < 1 ||
				decoded.channels > 2
			) {
				this.#fail(
					cue.id,
					generation,
					"the decoded duration or channel count differs from the defs"
				);
				return;
			}
			const type = take.codec === "aac" ? AAC_TYPE : OPUS_TYPE;
			const blob = new Blob([bytes], { type });
			const create = this.#deps.createObjectUrl ?? ((value: Blob) => URL.createObjectURL(value));
			const revoke = this.#deps.revokeObjectUrl ?? ((value: string) => URL.revokeObjectURL(value));
			const url = create(blob);
			held = {
				url,
				cueId: cue.id,
				format: [take.codec === "aac" ? AAC_FORMAT : OPUS_FORMAT],
				codec: take.codec,
				compressedBytes: bytes.byteLength,
				decodedBytes: Math.ceil((take.duration_ms / 1000) * DECODED_BYTES_PER_SECOND),
				lastUsed: this.#now
			};
			this.#held.set(take.hash, held);
			this.#evict(revoke, take.hash);
		} catch (error) {
			this.#fail(cue.id, generation, String(error));
			return;
		}
		if (held === null || generation !== this.#generation) {
			if (held !== null) {
				const revoke =
					this.#deps.revokeObjectUrl ?? ((value: string) => URL.revokeObjectURL(value));
				revoke(held.url);
				this.#held.delete(take.hash);
			}
			return;
		}
		this.#states.set(cue.id, { status: "ready", held });
		this.#deps.onChange?.();
	}

	#pickTake(cue: ModSoundCue): ModSoundTake | null {
		const canPlay = this.#deps.canPlayType ?? ((type: string) => new Audio().canPlayType(type));
		const supportsAac = canPlay(AAC_MIME) !== "";
		const group = cue.takes.filter((take) =>
			supportsAac ? take.codec === "aac" : take.codec === "opus"
		);
		if (group.length === 0) return null;
		return group[Math.floor(Math.random() * group.length)];
	}

	#evict(revoke: (url: string) => void, keepHash: string): void {
		let compressed = 0;
		let decoded = 0;
		for (const held of this.#held.values()) {
			compressed += held.compressedBytes;
			decoded += held.decodedBytes;
		}
		if (compressed <= MAX_COMPRESSED_HELD && decoded <= MAX_DECODED_HELD) return;
		const candidates = [...this.#held.entries()]
			.filter(([hash]) => hash !== keepHash)
			.filter(([hash, held]) => !this.#isPinned(held.cueId))
			.filter(([, held]) => this.#now - held.lastUsed >= MIN_EVICTION_AGE_MS)
			.sort((a, b) => a[1].lastUsed - b[1].lastUsed);
		for (const [hash, held] of candidates) {
			if (compressed <= MAX_COMPRESSED_HELD && decoded <= MAX_DECODED_HELD) break;
			revoke(held.url);
			this.#deps.onEvict?.(held.url);
			this.#held.delete(hash);
			compressed -= held.compressedBytes;
			decoded -= held.decodedBytes;
			for (const [id, state] of this.#states) {
				if (state.status === "ready" && state.held === held) this.#states.delete(id);
			}
		}
	}

	#fail(id: string, generation: number, reason: string): void {
		if (generation !== this.#generation) return;
		this.#states.set(id, { status: "failed" });
		this.#logOnce(`fail:${id}`, "error", `Sound "${id}" is silent: ${reason}.`);
		this.#deps.onChange?.();
	}

	#logOnce(key: string, level: "warn" | "error", message: string): void {
		if (this.#logged.has(key)) return;
		this.#logged.add(key);
		this.#report[level](message);
	}

	/** Drops the registry, aborts the generation and unloads every mod blob. */
	clear(): void {
		this.#generation += 1;
		this.#aborts.abort();
		this.#aborts = new AbortController();
		this.#cues.clear();
		this.#states.clear();
		this.#logged.clear();
		this.#pins.clear();
		this.#cacheKey = null;
		const revoke = this.#deps.revokeObjectUrl ?? ((url: string) => URL.revokeObjectURL(url));
		for (const held of this.#held.values()) {
			revoke(held.url);
			this.#deps.onEvict?.(held.url);
		}
		this.#held.clear();
		this.#deps.onChange?.();
	}
}
