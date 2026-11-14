import { describe, expect, it, vi } from "vitest";
import { AnimationClip, Group } from "three";
import {
	TrustedModelCache,
	type LoadedModel,
	type ModelCacheOptions
} from "$components/game/three/assetModels";
import { verifyAssetBytes } from "$components/game/three/assetTrust";

const ORIGIN = "https://playuni.app";
const URL = `${ORIGIN}/assets/test/dice/model/high/833d24d52f5a4349`;
const HASH = "833d24d52f5a4349fa4874c21589d9b21a3fe3a2d2667d39005d2f111409e0ac";
const BYTES = new TextEncoder().encode("dice-model-bytes").buffer;

function loaded(): LoadedModel {
	return { scene: new Group(), animations: [new AnimationClip("tumble", 1, [])] };
}

function cache(overrides: ModelCacheOptions = {}) {
	const fetchBytes = vi.fn(async () => BYTES);
	const parse = vi.fn(async () => loaded());
	const value = new TrustedModelCache({ origin: () => ORIGIN, fetchBytes, parse, ...overrides });
	return { value, fetchBytes, parse };
}

describe("TrustedModelCache", () => {
	it("verifies the bytes, parses once and caches by content hash", async () => {
		const { value, fetchBytes, parse } = cache();
		const first = await value.get(URL, HASH);
		const second = await value.get(URL, HASH);

		expect(first).not.toBeNull();
		expect(second).toBe(first);
		expect(fetchBytes).toHaveBeenCalledTimes(1);
		expect(parse).toHaveBeenCalledTimes(1);
		expect(await verifyAssetBytes(BYTES, HASH)).toBe(true);
	});

	it("shares one request between concurrent gets", async () => {
		const { value, fetchBytes } = cache();
		const [first, second] = await Promise.all([value.get(URL, HASH), value.get(URL, HASH)]);

		expect(first).toBe(second);
		expect(fetchBytes).toHaveBeenCalledTimes(1);
	});

	it("uses the URL suffix when no declared hash is given", async () => {
		const { value } = cache();
		expect(await value.get(URL)).not.toBeNull();
	});

	it("rejects an unverifiable URL without fetching", async () => {
		const { value, fetchBytes } = cache();
		expect(await value.get(`${ORIGIN}/assets/test/dice/model/high/dice.glb`)).toBeNull();
		expect(await value.get("https://evil.example/dice.glb", HASH)).toBeNull();
		expect(fetchBytes).not.toHaveBeenCalled();
	});

	it("rejects a hash mismatch without parsing", async () => {
		const { value, parse } = cache();
		expect(await value.get(URL, "0".repeat(64))).toBeNull();
		expect(parse).not.toHaveBeenCalled();
	});

	it("returns null when the parse fails and retries on the next get", async () => {
		const parse = vi
			.fn<(bytes: ArrayBuffer) => Promise<LoadedModel>>()
			.mockRejectedValueOnce(new Error("bad glb"))
			.mockResolvedValueOnce(loaded());
		const { value, fetchBytes } = cache({ parse });

		expect(await value.get(URL, HASH)).toBeNull();
		expect(await value.get(URL, HASH)).not.toBeNull();
		expect(fetchBytes).toHaveBeenCalledTimes(2);
	});
});
