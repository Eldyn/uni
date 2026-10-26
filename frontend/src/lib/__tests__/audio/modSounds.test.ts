import { describe, expect, it, vi } from "vitest";
import { ModSounds, type ModSoundsDeps } from "$lib/audio/modSounds";

// SHA-256 of [1, 2, 3, 4, 5].
const BYTES_HASH = "74f81fe167d99b4cb41d6d0ccda82278caee9f3e2f25d5e5a3936ff3dcec60d0";

function hash(_bytes: ArrayBuffer): string {
	return BYTES_HASH;
}

const BYTES = new Uint8Array([1, 2, 3, 4, 5]).buffer;

const flushMicrotasks = () => new Promise((resolve) => setTimeout(resolve, 0));

interface Harness {
	layer: ModSounds;
	fetch: ReturnType<typeof vi.fn>;
	decode: ReturnType<typeof vi.fn>;
	revoked: string[];
	create: ReturnType<typeof vi.fn>;
	payload: () => unknown;
}

function harness(overrides: Partial<ModSoundsDeps> = {}, bytes = BYTES): Harness {
	const revoked: string[] = [];
	const create = vi.fn(() => `blob:${revoked.length}`);
	const fetch = vi.fn(async () => bytes.slice(0));
	const decode = vi.fn(async () => ({ durationMs: 1000, channels: 2 }));
	const layer = new ModSounds({
		fetchBytes: fetch,
		decode,
		createObjectUrl: create,
		revokeObjectUrl: (url) => revoked.push(url),
		canPlayType: () => "probably",
		origin: () => "https://uni.test",
		onChange: () => undefined,
		...overrides
	});
	const payload = () => ({
		mods: [
			{
				id: "sfxmod",
				sounds: [
					{
						id: "sfxmod:apple",
						takes: [
							{
								url: "/assets/sfxmod/sfx/sound/low/abcd1234",
								hash: hash(bytes),
								codec: "aac",
								bytes: bytes.byteLength,
								duration_ms: 1000
							}
						],
						gain: 0.8,
						pitch_range: [1, 1],
						channel: "board",
						cooldown_ms: 60,
						max_concurrent: 3,
						priority: 5
					}
				]
			}
		]
	});
	return { layer, fetch, decode, revoked, create, payload };
}

describe("ModSounds", () => {
	it("loads, verifies and exposes a dynamic definition", async () => {
		const h = harness();
		h.layer.ingestDefs(h.payload());
		expect(h.layer.has("sfxmod:apple")).toBe(true);
		expect(h.layer.definitionFor("sfxmod:apple")).toBeUndefined();

		h.layer.load("sfxmod:apple");
		await vi.waitFor(() => expect(h.layer.definitionFor("sfxmod:apple")).toBeDefined());

		const def = h.layer.definitionFor("sfxmod:apple");
		expect(def?.volume).toBe(0.8);
		expect(def?.minIntervalMs).toBe(60);
		expect(def?.maxConcurrent).toBe(3);
		expect(def?.format).toEqual(["m4a"]);
		expect(def?.variants).toEqual(["blob:0"]);
		expect(h.fetch).toHaveBeenCalledOnce();
	});

	it("rejects a cross-origin URL before any fetch", () => {
		const h = harness();
		const payload = h.payload() as {
			mods: { sounds: { takes: { url: string }[] }[] }[];
		};
		payload.mods[0].sounds[0].takes[0].url = "https://evil.test/a.m4a";
		h.layer.ingestDefs(payload);
		expect(h.layer.has("sfxmod:apple")).toBe(false);
		h.layer.load("sfxmod:apple");
		expect(h.fetch).not.toHaveBeenCalled();
	});

	it("rejects bytes that do not match the full hash", async () => {
		const h = harness({ fetchBytes: async () => new Uint8Array([9, 9, 9]).buffer });
		h.layer.ingestDefs(h.payload());
		h.layer.load("sfxmod:apple");
		await vi.waitFor(() => expect(h.layer.failed("sfxmod:apple")).toBe(true));
		expect(h.create).not.toHaveBeenCalled();
	});

	it("rejects a listed size that differs from the bytes", async () => {
		const h = harness();
		const payload = h.payload() as {
			mods: { sounds: { takes: { bytes: number }[] }[] }[];
		};
		payload.mods[0].sounds[0].takes[0].bytes = 99;
		h.layer.ingestDefs(payload);
		h.layer.load("sfxmod:apple");
		await vi.waitFor(() => expect(h.layer.failed("sfxmod:apple")).toBe(true));
	});

	it("rejects a decoded duration or channel mismatch", async () => {
		const h = harness({ decode: async () => ({ durationMs: 5000, channels: 2 }) });
		h.layer.ingestDefs(h.payload());
		h.layer.load("sfxmod:apple");
		await vi.waitFor(() => expect(h.layer.failed("sfxmod:apple")).toBe(true));
		expect(h.create).not.toHaveBeenCalled();
	});

	it("picks the Opus group when the engine reports no AAC", async () => {
		const h = harness({ canPlayType: () => "" });
		const payload = h.payload() as {
			mods: { sounds: { takes: unknown[] }[] }[];
		};
		payload.mods[0].sounds[0].takes.push({
			url: "/assets/sfxmod/sfx/sound/low/beef5678",
			hash: hash(BYTES),
			codec: "opus",
			bytes: BYTES.byteLength,
			duration_ms: 1000
		});
		h.layer.ingestDefs(payload);
		h.layer.load("sfxmod:apple");
		await vi.waitFor(() => expect(h.layer.definitionFor("sfxmod:apple")).toBeDefined());
		expect(h.layer.definitionFor("sfxmod:apple")?.format).toEqual(["ogg"]);
		expect(h.fetch).toHaveBeenCalledWith(
			"/assets/sfxmod/sfx/sound/low/beef5678",
			expect.any(AbortSignal)
		);
	});

	it("drops a result that arrives after clear() and revokes it", async () => {
		let resolveFetch: (bytes: ArrayBuffer) => void = () => undefined;
		const pending = new Promise<ArrayBuffer>((resolve) => {
			resolveFetch = resolve;
		});
		const h = harness({ fetchBytes: () => pending });
		h.layer.ingestDefs(h.payload());
		h.layer.load("sfxmod:apple");
		h.layer.clear();
		resolveFetch(BYTES.slice(0));
		await vi.waitFor(() => expect(h.revoked.length).toBe(1));
		expect(h.layer.has("sfxmod:apple")).toBe(false);
		expect(h.layer.definitionFor("sfxmod:apple")).toBeUndefined();
	});

	it("aborts an in-flight fetch on clear and starts a fresh signal next generation", async () => {
		const signals: (AbortSignal | undefined)[] = [];
		const pending = (signal?: AbortSignal) => {
			signals.push(signal);
			return new Promise<ArrayBuffer>(() => undefined);
		};
		const h = harness({ fetchBytes: (_url, signal) => pending(signal) });
		h.layer.ingestDefs(h.payload());
		h.layer.load("sfxmod:apple");
		expect(signals).toHaveLength(1);
		expect(signals[0]?.aborted).toBe(false);

		h.layer.clear();
		expect(signals[0]?.aborted).toBe(true);

		h.layer.ingestDefs(h.payload());
		h.layer.load("sfxmod:apple");
		expect(signals).toHaveLength(2);
		expect(signals[1]).not.toBe(signals[0]);
		expect(signals[1]?.aborted).toBe(false);
	});

	it("never registers a result whose fetch was aborted", async () => {
		const h = harness({
			fetchBytes: (_url, signal) =>
				new Promise<ArrayBuffer>((_resolve, reject) => {
					signal?.addEventListener("abort", () => reject(new Error("aborted")));
				})
		});
		h.layer.ingestDefs(h.payload());
		h.layer.load("sfxmod:apple");

		h.layer.clear();
		await flushMicrotasks();

		expect(h.create).not.toHaveBeenCalled();
		expect(h.layer.definitionFor("sfxmod:apple")).toBeUndefined();
	});

	it("never registers a core id or a foreign id", () => {
		const h = harness();
		h.layer.ingestDefs({
			mods: [
				{
					id: "sfxmod",
					sounds: [
						{ id: "sfxmod:sfx.ui.tick", takes: [] },
						{ id: "other:apple", takes: [] }
					]
				}
			]
		});
		expect(h.layer.has("sfxmod:sfx.ui.tick")).toBe(false);
		expect(h.layer.has("other:apple")).toBe(false);
	});

	it("clear() revokes every held blob and empties the registry", async () => {
		const h = harness();
		h.layer.ingestDefs(h.payload());
		h.layer.load("sfxmod:apple");
		await vi.waitFor(() => expect(h.layer.definitionFor("sfxmod:apple")).toBeDefined());
		h.layer.clear();
		expect(h.revoked).toEqual(["blob:0"]);
		expect(h.layer.has("sfxmod:apple")).toBe(false);
	});

	it("prefetch honours the cue limit and skips already loading cues", async () => {
		const h = harness();
		const payload = h.payload() as {
			mods: { sounds: { id: string }[] }[];
		};
		payload.mods[0].sounds.push({ ...payload.mods[0].sounds[0], id: "sfxmod:pear" });
		h.layer.ingestDefs(payload);
		await h.layer.prefetch(["sfxmod:apple", "sfxmod:pear"], 1);
		expect(h.fetch).toHaveBeenCalledTimes(1);
	});
});

// INFO: Three takes whose declared hashes are prefixes of the real SHA-256, so
//       `verifyAssetBytes` accepts them while the held blobs stay distinct.
const EVICTION_TAKES = [
	{
		bytes: [1, 2, 3, 4, 5],
		hash: "74f81fe167d99b4cb41d6d0ccda82278caee9f3e2f25d5e5a3936ff3dcec60d0",
		url: "/assets/sfxmod/sfx/sound/low/take-a"
	},
	{
		bytes: [6, 7, 8, 9, 10],
		hash: "4ddc2df97f1240e735dba29aa3a0b7759d47650da609d46816f370d49efa80e7",
		url: "/assets/sfxmod/sfx/sound/low/take-b"
	},
	{
		bytes: [11, 12, 13, 14, 15],
		hash: "e8d9fa6e3c0e842df1594d9d938fe91df999f179e899899448aff5de6284381c",
		url: "/assets/sfxmod/sfx/sound/low/take-c"
	}
] as const;

const HELD_CUE_MS = 30_000;

interface EvictionHarness {
	layer: ModSounds;
	revoked: string[];
	evicted: string[];
	/** Moves the layer's clock forward without waiting. */
	advance: (ms: number) => void;
	/** Loads one of the three long cues and waits until it is ready. */
	ready: (id: string) => Promise<void>;
	payload: () => unknown;
}

function evictionHarness(): EvictionHarness {
	const revoked: string[] = [];
	const evicted: string[] = [];
	const bytesByUrl = new Map(EVICTION_TAKES.map((take) => [take.url, new Uint8Array(take.bytes)]));
	let now = 0;
	let created = 0;
	const layer = new ModSounds({
		fetchBytes: async (url) => bytesByUrl.get(url)!.buffer.slice(0),
		decode: async () => ({ durationMs: HELD_CUE_MS, channels: 2 }),
		createObjectUrl: () => `blob:${created++}`,
		revokeObjectUrl: (url) => revoked.push(url),
		onEvict: (url) => evicted.push(url),
		canPlayType: () => "probably",
		origin: () => "https://uni.test",
		now: () => now,
		onChange: () => undefined
	});
	const payload = () => ({
		mods: [
			{
				id: "sfxmod",
				sounds: EVICTION_TAKES.map((take, index) => ({
					id: `sfxmod:cue${index}`,
					takes: [
						{
							url: take.url,
							hash: take.hash,
							codec: "aac",
							bytes: take.bytes.length,
							duration_ms: HELD_CUE_MS
						}
					],
					gain: 1,
					pitch_range: [1, 1],
					channel: "board",
					cooldown_ms: 0,
					max_concurrent: 4,
					priority: 5
				}))
			}
		]
	});
	return {
		layer,
		revoked,
		evicted,
		advance: (ms) => {
			now += ms;
		},
		ready: async (id) => {
			layer.load(id);
			await vi.waitFor(() => expect(layer.definitionFor(id)).toBeDefined());
		},
		payload
	};
}

describe("ModSounds cache generation", () => {
	it("keeps a loaded cue when the cache key is unchanged", async () => {
		const h = harness();
		h.layer.ingestDefs(h.payload(), "key-1");
		h.layer.load("sfxmod:apple");
		await vi.waitFor(() => expect(h.layer.definitionFor("sfxmod:apple")).toBeDefined());

		h.layer.ingestDefs(h.payload(), "key-1");

		expect(h.layer.definitionFor("sfxmod:apple")).toBeDefined();
		expect(h.revoked).toEqual([]);
		expect(h.fetch).toHaveBeenCalledOnce();
	});

	it("replaces the registry and revokes its blobs when the cache key changes", async () => {
		const h = harness();
		h.layer.ingestDefs(h.payload(), "key-1");
		h.layer.load("sfxmod:apple");
		await vi.waitFor(() => expect(h.layer.definitionFor("sfxmod:apple")).toBeDefined());

		h.layer.ingestDefs(h.payload(), "key-2");

		expect(h.revoked).toEqual(["blob:0"]);
		expect(h.layer.has("sfxmod:apple")).toBe(true);
		expect(h.layer.definitionFor("sfxmod:apple")).toBeUndefined();
	});

	it("replaces a keyed registry when the next frame carries no key", async () => {
		const h = harness();
		h.layer.ingestDefs(h.payload(), "key-1");
		h.layer.load("sfxmod:apple");
		await vi.waitFor(() => expect(h.layer.definitionFor("sfxmod:apple")).toBeDefined());

		h.layer.ingestDefs(h.payload());

		expect(h.revoked).toEqual(["blob:0"]);
		expect(h.layer.definitionFor("sfxmod:apple")).toBeUndefined();
	});

	it("installs a payload under an unchanged key when the registry is empty", () => {
		const h = harness();
		h.layer.ingestDefs({ mods: [] }, "key-1");

		h.layer.ingestDefs(h.payload(), "key-1");

		expect(h.layer.has("sfxmod:apple")).toBe(true);
	});
});

describe("ModSounds eviction pins", () => {
	it("keeps a pinned cue under budget pressure", async () => {
		const h = evictionHarness();
		h.layer.ingestDefs(h.payload());

		h.layer.pin("sfxmod:cue0");
		await h.ready("sfxmod:cue0");
		h.advance(20_000);
		await h.ready("sfxmod:cue1");

		expect(h.layer.definitionFor("sfxmod:cue0")).toBeDefined();
		expect(h.revoked).toEqual([]);
		expect(h.evicted).toEqual([]);
	});

	it("evicts, revokes and reports an unpinned cue under budget pressure", async () => {
		const h = evictionHarness();
		h.layer.ingestDefs(h.payload());

		await h.ready("sfxmod:cue0");
		h.advance(20_000);
		await h.ready("sfxmod:cue1");

		expect(h.layer.definitionFor("sfxmod:cue0")).toBeUndefined();
		expect(h.revoked).toEqual(["blob:0"]);
		expect(h.evicted).toEqual(["blob:0"]);
	});

	it("drops a pinned cue once it is unpinned and a later load needs the bytes", async () => {
		const h = evictionHarness();
		h.layer.ingestDefs(h.payload());

		h.layer.pin("sfxmod:cue0");
		await h.ready("sfxmod:cue0");
		h.advance(20_000);
		await h.ready("sfxmod:cue1");
		h.layer.unpin("sfxmod:cue0");

		h.advance(20_000);
		await h.ready("sfxmod:cue2");

		expect(h.revoked).toContain("blob:0");
		expect(h.layer.definitionFor("sfxmod:cue0")).toBeUndefined();
		expect(h.layer.definitionFor("sfxmod:cue2")).toBeDefined();
	});

	it("stays pinned until the last unpin of a nested pin pair", async () => {
		const h = evictionHarness();
		h.layer.ingestDefs(h.payload());

		h.layer.pin("sfxmod:cue0");
		h.layer.pin("sfxmod:cue0");
		h.layer.unpin("sfxmod:cue0");
		await h.ready("sfxmod:cue0");
		h.advance(20_000);
		await h.ready("sfxmod:cue1");

		expect(h.layer.definitionFor("sfxmod:cue0")).toBeDefined();
		expect(h.revoked).toEqual([]);
	});
});
