import { describe, expect, it, vi } from "vitest";
import { ModSounds, type ModSoundsDeps } from "$lib/audio/modSounds";

// SHA-256 of [1, 2, 3, 4, 5].
const BYTES_HASH = "74f81fe167d99b4cb41d6d0ccda82278caee9f3e2f25d5e5a3936ff3dcec60d0";

function hash(_bytes: ArrayBuffer): string {
	return BYTES_HASH;
}

const BYTES = new Uint8Array([1, 2, 3, 4, 5]).buffer;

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
		expect(h.fetch).toHaveBeenCalledWith("/assets/sfxmod/sfx/sound/low/beef5678");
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
