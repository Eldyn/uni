import { describe, expect, it, vi } from "vitest";
import { TrustedShaderCache, type ShaderCacheOptions } from "$components/game/three/assetShaders";

const ORIGIN = "https://playuni.app";
const SOURCE = "vec4 modFragment(vec2 uv, vec4 face) { return face; }\n";
const BYTES = new TextEncoder().encode(SOURCE).buffer;
const HASH = await sha256Hex(BYTES);
const URL = `${ORIGIN}/assets/test/glow/shader/high/${HASH.slice(0, 16)}`;

function cache(overrides: ShaderCacheOptions = {}) {
	const fetchBytes = vi.fn(async () => BYTES);
	const value = new TrustedShaderCache({ origin: () => ORIGIN, fetchBytes, ...overrides });
	return { value, fetchBytes };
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
			const bytes = new TextEncoder().encode(`${label} shader source`).buffer;
			const hash = await sha256Hex(bytes);
			return {
				label,
				bytes,
				hash,
				url: `${ORIGIN}/assets/test/${label}/shader/high/${hash.slice(0, 16)}`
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
	const value = new TrustedShaderCache({ origin: () => ORIGIN, fetchBytes, capacity });
	return { value, fetchBytes };
}

describe("TrustedShaderCache", () => {
	it("verifies the bytes, decodes once and caches by content hash", async () => {
		const { value, fetchBytes } = cache();
		const first = await value.acquire(URL, HASH);
		const second = await value.acquire(URL, HASH);

		expect(first?.source).toBe(SOURCE);
		expect(second?.source).toBe(SOURCE);
		expect(fetchBytes).toHaveBeenCalledTimes(1);
	});

	it("shares one request between concurrent acquires", async () => {
		const { value, fetchBytes } = cache();
		const [first, second] = await Promise.all([value.acquire(URL, HASH), value.acquire(URL, HASH)]);

		expect(first?.source).toBe(SOURCE);
		expect(second?.source).toBe(SOURCE);
		expect(fetchBytes).toHaveBeenCalledTimes(1);
	});

	it("uses the URL suffix when no declared hash is given", async () => {
		const { value } = cache();
		expect((await value.acquire(URL))?.source).toBe(SOURCE);
	});

	it("rejects an unverifiable URL without fetching", async () => {
		const { value, fetchBytes } = cache();
		expect(await value.acquire(`${ORIGIN}/assets/test/glow/shader/high/glow.frag`)).toBeNull();
		expect(await value.acquire("https://evil.example/glow.frag", HASH)).toBeNull();
		expect(fetchBytes).not.toHaveBeenCalled();
	});

	it("rejects a hash mismatch", async () => {
		const { value } = cache();
		expect(await value.acquire(URL, "0".repeat(64))).toBeNull();
	});

	it("rejects invalid UTF-8 and retries on the next acquire", async () => {
		const bad = new Uint8Array([0xc3, 0x28]).buffer;
		const fetchBytes = vi
			.fn<(url: string) => Promise<ArrayBuffer>>()
			.mockResolvedValueOnce(bad)
			.mockResolvedValueOnce(BYTES);
		const { value } = cache({ fetchBytes });

		expect(await value.acquire(URL, HASH)).toBeNull();
		expect((await value.acquire(URL, HASH))?.source).toBe(SOURCE);
		expect(fetchBytes).toHaveBeenCalledTimes(2);
	});

	it("returns null when the fetch fails", async () => {
		const fetchBytes = vi.fn(async () => {
			throw new Error("offline");
		});
		const { value } = cache({ fetchBytes });
		expect(await value.acquire(URL, HASH)).toBeNull();
	});
});

describe("TrustedShaderCache budget", () => {
	it("evicts the least recently used source", async () => {
		const [a, b, c] = await fixtures(["a", "b", "c"]);
		const { value, fetchBytes } = budgetCache([a, b, c], 2);

		await value.acquire(a.url, a.hash);
		await value.acquire(b.url, b.hash);
		await value.acquire(a.url, a.hash);
		await value.acquire(c.url, c.hash);

		expect(fetchBytes.mock.calls.filter(([url]) => url === a.url)).toHaveLength(1);
		await value.acquire(b.url, b.hash);
		expect(fetchBytes.mock.calls.filter(([url]) => url === b.url)).toHaveLength(2);
	});

	it("reads a live capacity getter on every acquire", async () => {
		const [a, b] = await fixtures(["a", "b"]);
		let capacity = 2;
		const { value, fetchBytes } = budgetCache([a, b], () => capacity);

		await value.acquire(a.url, a.hash);
		await value.acquire(b.url, b.hash);

		capacity = 1;
		await value.acquire(a.url, a.hash);
		await value.acquire(b.url, b.hash);
		expect(fetchBytes.mock.calls.filter(([url]) => url === b.url)).toHaveLength(2);
	});

	it("clear drops every source", async () => {
		const [a] = await fixtures(["a"]);
		const { value, fetchBytes } = budgetCache([a], 4);

		await value.acquire(a.url, a.hash);
		value.clear();
		await value.acquire(a.url, a.hash);
		expect(fetchBytes).toHaveBeenCalledTimes(2);
	});
});
