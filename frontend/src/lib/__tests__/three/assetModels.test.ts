import { describe, expect, it, vi } from "vitest";
import { AnimationClip, BoxGeometry, Group, Mesh, MeshStandardMaterial } from "three";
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

async function sha256Hex(bytes: ArrayBuffer): Promise<string> {
	const digest = await crypto.subtle.digest("SHA-256", bytes);
	return Array.from(new Uint8Array(digest), (b) => b.toString(16).padStart(2, "0")).join("");
}

interface Fixture {
	label: string;
	url: string;
	hash: string;
	bytes: ArrayBuffer;
}

async function fixtures(labels: string[]): Promise<Fixture[]> {
	return Promise.all(
		labels.map(async (label) => {
			const bytes = new TextEncoder().encode(label).buffer;
			const hash = await sha256Hex(bytes);
			return {
				label,
				bytes,
				hash,
				url: `${ORIGIN}/assets/test/${label}/model/high/${hash.slice(0, 16)}`
			};
		})
	);
}

function budgetCache(all: Fixture[], capacity: number | (() => number)) {
	const bytesByUrl = new Map(all.map((fixture) => [fixture.url, fixture.bytes]));
	const fetchBytes = vi.fn(async (url: string) => {
		const bytes = bytesByUrl.get(url);
		if (bytes === undefined) throw new Error("missing fixture");
		return bytes;
	});
	const parse = vi.fn(async (bytes: ArrayBuffer) => {
		const scene = new Group();
		const mesh = new Mesh(new BoxGeometry(), new MeshStandardMaterial());
		mesh.name = new TextDecoder().decode(bytes);
		scene.add(mesh);
		return { scene, animations: [] };
	});
	const value = new TrustedModelCache({ origin: () => ORIGIN, fetchBytes, parse, capacity });
	return { value, fetchBytes, parse };
}

function firstMesh(model: LoadedModel): Mesh {
	return model.scene.children[0] as Mesh;
}

describe("TrustedModelCache", () => {
	it("verifies the bytes, parses once and caches by content hash", async () => {
		const { value, fetchBytes, parse } = cache();
		const first = await value.acquire(URL, HASH);
		const second = await value.acquire(URL, HASH);

		expect(first).not.toBeNull();
		expect(second?.model).toBe(first?.model);
		expect(fetchBytes).toHaveBeenCalledTimes(1);
		expect(parse).toHaveBeenCalledTimes(1);
		expect(await verifyAssetBytes(BYTES, HASH)).toBe(true);
	});

	it("shares one request between concurrent acquires", async () => {
		const { value, fetchBytes } = cache();
		const [first, second] = await Promise.all([value.acquire(URL, HASH), value.acquire(URL, HASH)]);

		expect(first?.model).toBe(second?.model);
		expect(fetchBytes).toHaveBeenCalledTimes(1);
	});

	it("uses the URL suffix when no declared hash is given", async () => {
		const { value } = cache();
		expect(await value.acquire(URL)).not.toBeNull();
	});

	it("rejects an unverifiable URL without fetching", async () => {
		const { value, fetchBytes } = cache();
		expect(await value.acquire(`${ORIGIN}/assets/test/dice/model/high/dice.glb`)).toBeNull();
		expect(await value.acquire("https://evil.example/dice.glb", HASH)).toBeNull();
		expect(fetchBytes).not.toHaveBeenCalled();
	});

	it("rejects a hash mismatch without parsing", async () => {
		const { value, parse } = cache();
		expect(await value.acquire(URL, "0".repeat(64))).toBeNull();
		expect(parse).not.toHaveBeenCalled();
	});

	it("returns null when the parse fails and retries on the next acquire", async () => {
		const parse = vi
			.fn<(bytes: ArrayBuffer) => Promise<LoadedModel>>()
			.mockRejectedValueOnce(new Error("bad glb"))
			.mockResolvedValueOnce(loaded());
		const { value, fetchBytes } = cache({ parse });

		expect(await value.acquire(URL, HASH)).toBeNull();
		expect(await value.acquire(URL, HASH)).not.toBeNull();
		expect(fetchBytes).toHaveBeenCalledTimes(2);
	});
});

describe("TrustedModelCache budget", () => {
	it("evicts the least recently used idle model and disposes it", async () => {
		const [a, b, c] = await fixtures(["a", "b", "c"]);
		const { value, fetchBytes } = budgetCache([a, b, c], 2);

		const leaseA = await value.acquire(a.url, a.hash);
		const meshA = firstMesh(leaseA!.model);
		const disposeA = vi.spyOn(meshA.geometry, "dispose");
		leaseA!.release();
		(await value.acquire(b.url, b.hash))!.release();
		const leaseC = await value.acquire(c.url, c.hash);

		expect(disposeA).toHaveBeenCalledTimes(1);
		expect(await value.acquire(a.url, a.hash)).not.toBeNull();
		expect(fetchBytes).toHaveBeenCalledTimes(4);
		leaseC!.release();
	});

	it("keeps a leased model past the cap and evicts it once released", async () => {
		const [a, b, c] = await fixtures(["a", "b", "c"]);
		const { value } = budgetCache([a, b, c], 1);

		const leaseA = await value.acquire(a.url, a.hash);
		const disposeA = vi.spyOn(firstMesh(leaseA!.model).geometry, "dispose");

		const leaseB = await value.acquire(b.url, b.hash);
		const disposeB = vi.spyOn(firstMesh(leaseB!.model).geometry, "dispose");
		leaseB!.release();

		expect(disposeB).toHaveBeenCalledTimes(1);
		expect(disposeA).not.toHaveBeenCalled();

		leaseA!.release();
		const leaseC = await value.acquire(c.url, c.hash);
		expect(disposeA).toHaveBeenCalledTimes(1);
		leaseC!.release();
	});

	it("refreshes recency on a cache hit", async () => {
		const [a, b, c] = await fixtures(["a", "b", "c"]);
		const { value, fetchBytes } = budgetCache([a, b, c], 2);

		(await value.acquire(a.url, a.hash))!.release();
		(await value.acquire(b.url, b.hash))!.release();
		(await value.acquire(a.url, a.hash))!.release();
		(await value.acquire(c.url, c.hash))!.release();

		expect(fetchBytes.mock.calls.filter(([url]) => url === a.url)).toHaveLength(1);
		expect(fetchBytes.mock.calls.filter(([url]) => url === b.url)).toHaveLength(1);

		await value.acquire(b.url, b.hash);
		expect(fetchBytes.mock.calls.filter(([url]) => url === b.url)).toHaveLength(2);
	});

	it("ignores a repeated release", async () => {
		const [a] = await fixtures(["a"]);
		const { value, fetchBytes } = budgetCache([a], 1);
		const lease = await value.acquire(a.url, a.hash);

		lease!.release();
		lease!.release();

		expect(await value.acquire(a.url, a.hash)).not.toBeNull();
		expect(fetchBytes).toHaveBeenCalledTimes(1);
	});

	it("clear disposes idle models and defers leased ones", async () => {
		const [a, b] = await fixtures(["a", "b"]);
		const { value } = budgetCache([a, b], 4);

		const leaseA = await value.acquire(a.url, a.hash);
		const disposeA = vi.spyOn(firstMesh(leaseA!.model).geometry, "dispose");
		const leaseB = await value.acquire(b.url, b.hash);
		const disposeB = vi.spyOn(firstMesh(leaseB!.model).geometry, "dispose");

		leaseA!.release();
		value.clear();

		expect(disposeA).toHaveBeenCalledTimes(1);
		expect(disposeB).not.toHaveBeenCalled();

		leaseB!.release();
		expect(disposeB).toHaveBeenCalledTimes(1);
	});

	it("reads a live capacity getter on every eviction", async () => {
		const [a, b] = await fixtures(["a", "b"]);
		let capacity = 2;
		const { value, fetchBytes } = budgetCache([a, b], () => capacity);

		(await value.acquire(a.url, a.hash))!.release();
		(await value.acquire(b.url, b.hash))!.release();

		capacity = 1;
		(await value.acquire(a.url, a.hash))!.release();

		await value.acquire(b.url, b.hash);
		expect(fetchBytes.mock.calls.filter(([url]) => url === b.url)).toHaveLength(2);
	});
});
