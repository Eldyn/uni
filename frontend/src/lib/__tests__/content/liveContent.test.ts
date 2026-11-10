import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";

vi.mock("virtual:avatar-catalogue", async () => {
	const { liveDocument } = await import("./contentFixtures");
	const document = liveDocument({ hero: [] });
	document.catalogue.items = (document.catalogue.items as { id: string }[]).filter(
		(item) => item.id !== "uni:eyes_live"
	);
	return { default: document.catalogue };
});
vi.mock("virtual:rule-catalogue", () => ({
	default: { official: ["wild_skip"], items: [] }
}));

import { getItem, resetContentCache } from "$lib/avatar/catalogue";
import { createMemoryContentBackend, type ContentBackend } from "$lib/content/contentStore";
import { createLiveContent, type LiveContentDeps } from "$lib/content/liveContent";
import { resetServerClock, serverNow } from "$lib/content/serverClock";
import { ContentUpdateStore } from "$lib/stores/contentUpdate.svelte";
import { liveDocument } from "./contentFixtures";

const ETAG = '"cv-2-abc"';

function catalogueResponse(version: number, overrides: Record<string, unknown> = {}) {
	const document = liveDocument();
	return new Response(
		JSON.stringify({
			content_version: version,
			schema: 1,
			server_time: 2_000_000,
			...document,
			...overrides
		}),
		{ status: 200, headers: { ETag: `"cv-${version}-abc"` } }
	);
}

interface Harness {
	backend: ContentBackend;
	update: ContentUpdateStore;
	fetchMock: ReturnType<typeof vi.fn>;
	deps: LiveContentDeps;
}

function harness(overrides: Partial<LiveContentDeps> = {}): Harness {
	const backend = createMemoryContentBackend();
	const update = new ContentUpdateStore({ reload: vi.fn() });
	const fetchMock = vi.fn(async () => new Response(null, { status: 304 }));
	const deps: LiveContentDeps = {
		backend,
		update,
		fetch: fetchMock as unknown as typeof fetch,
		appVersion: "0.7.0",
		idbBudgetMs: 300,
		...overrides
	};
	return { backend, update, fetchMock, deps };
}

beforeEach(() => {
	resetContentCache();
	resetServerClock();
});

afterEach(() => {
	vi.useRealTimers();
	vi.restoreAllMocks();
});

describe("startup install from IndexedDB", () => {
	it("installs a cached version above the bundled one", async () => {
		const { backend, deps } = harness();
		const document = liveDocument();
		await backend.write({ contentVersion: 2, etag: ETAG, ...document });
		const live = createLiveContent(deps);
		await live.install();
		expect(getItem("uni:eyes_live")).toBeDefined();
		expect(live.installedVersion).toBe(2);
	});

	it("keeps the bundled content when nothing is cached", async () => {
		const live = createLiveContent(harness().deps);
		await live.install();
		expect(getItem("uni:eyes_live")).toBeUndefined();
		expect(live.installedVersion).toBe(0);
	});

	it("ignores a cached version that is not above the bundled one", async () => {
		const { backend, deps } = harness();
		await backend.write({ contentVersion: 0, etag: null, ...liveDocument() });
		await createLiveContent(deps).install();
		expect(getItem("uni:eyes_live")).toBeUndefined();
	});

	it("keeps the bundled content when the cached document is invalid", async () => {
		const { backend, deps } = harness();
		await backend.write({ contentVersion: 2, etag: ETAG, catalogue: {}, rules: {} });
		const live = createLiveContent(deps);
		await live.install();
		expect(getItem("uni:round")).toBeDefined();
		expect(live.installedVersion).toBe(0);
	});

	it("gates the cached document before it installs", async () => {
		const { backend, deps } = harness();
		const document = liveDocument();
		(document.catalogue.items as Record<string, unknown>[])[3].min_client = "0.8.0";
		await backend.write({ contentVersion: 2, etag: ETAG, ...document });
		await createLiveContent(deps).install();
		expect(getItem("uni:eyes_live")).toBeUndefined();
	});

	it("falls back to the bundled content when storage is slow", async () => {
		vi.useFakeTimers();
		const slow: ContentBackend = {
			read: () => new Promise(() => {}),
			write: async () => {},
			clear: async () => {}
		};
		const live = createLiveContent(harness({ backend: slow }).deps);
		const done = live.install();
		await vi.advanceTimersByTimeAsync(300);
		await done;
		expect(live.installedVersion).toBe(0);
	});

	it("falls back to the bundled content when storage throws", async () => {
		const broken: ContentBackend = {
			read: async () => {
				throw new Error("blocked");
			},
			write: async () => {},
			clear: async () => {}
		};
		await expect(createLiveContent(harness({ backend: broken }).deps).install()).resolves.toBe(
			undefined
		);
	});
});

describe("checking the server", () => {
	it("sends the stored etag as If-None-Match", async () => {
		const { backend, deps, fetchMock } = harness();
		await backend.write({ contentVersion: 2, etag: ETAG, ...liveDocument() });
		const live = createLiveContent(deps);
		await live.install();
		await live.check();
		const [url, init] = fetchMock.mock.calls[0] as [string, RequestInit];
		expect(url).toBe("/content/catalogue");
		expect(new Headers(init.headers).get("If-None-Match")).toBe(ETAG);
	});

	it("sends no validator when nothing is cached", async () => {
		const { deps, fetchMock } = harness();
		await createLiveContent(deps).check();
		const init = fetchMock.mock.calls[0][1] as RequestInit;
		expect(new Headers(init.headers).has("If-None-Match")).toBe(false);
	});

	it("does nothing on a 304", async () => {
		const { deps, update, backend } = harness();
		await createLiveContent(deps).check();
		expect(update.available).toBe(false);
		expect(await backend.read()).toBeUndefined();
	});

	it("stores a newer version and announces it without installing", async () => {
		const { deps, update, backend, fetchMock } = harness();
		fetchMock.mockResolvedValue(catalogueResponse(3));
		const live = createLiveContent(deps);
		await live.check();
		expect(update.available).toBe(true);
		expect(update.version).toBe(3);
		expect((await backend.read())?.contentVersion).toBe(3);
		expect((await backend.read())?.etag).toBe('"cv-3-abc"');
		expect(getItem("uni:eyes_live")).toBeUndefined();
		expect(live.installedVersion).toBe(0);
	});

	it("ignores a version that is not above the installed one", async () => {
		const { deps, update, backend, fetchMock } = harness();
		await backend.write({ contentVersion: 3, etag: '"cv-3-abc"', ...liveDocument() });
		const live = createLiveContent(deps);
		await live.install();
		fetchMock.mockResolvedValue(catalogueResponse(3));
		await live.check();
		expect(update.available).toBe(false);
	});

	it("shows nothing when the new document is invalid", async () => {
		const { deps, update, backend, fetchMock } = harness();
		fetchMock.mockResolvedValue(catalogueResponse(3, { catalogue: { version: 1 } }));
		await createLiveContent(deps).check();
		expect(update.available).toBe(false);
		expect(await backend.read()).toBeUndefined();
	});

	it("validates against the live rule-set ids", async () => {
		const { deps, update, fetchMock } = harness();
		const document = liveDocument({ hero: ["uni:rules_missing"] });
		fetchMock.mockResolvedValue(catalogueResponse(3, document));
		await createLiveContent(deps).check();
		expect(update.available).toBe(false);
	});

	it("shows nothing on a network failure or a server error", async () => {
		const { deps, update, fetchMock } = harness();
		const live = createLiveContent(deps);
		fetchMock.mockRejectedValueOnce(new Error("offline"));
		await live.check();
		fetchMock.mockResolvedValueOnce(new Response("nope", { status: 500 }));
		await live.check();
		fetchMock.mockResolvedValueOnce(new Response("not json", { status: 200 }));
		await live.check();
		expect(update.available).toBe(false);
	});

	it("keeps one request in flight", async () => {
		const { deps, fetchMock } = harness();
		let finish: (response: Response) => void = () => {};
		fetchMock.mockReturnValue(new Promise<Response>((resolve) => (finish = resolve)));
		const live = createLiveContent(deps);
		const first = live.check();
		const second = live.check();
		finish(new Response(null, { status: 304 }));
		await Promise.all([first, second]);
		expect(fetchMock).toHaveBeenCalledOnce();
	});

	it("stores the server clock skew from server_time", async () => {
		const { deps, fetchMock } = harness();
		const deviceMs = Date.now();
		fetchMock.mockResolvedValue(catalogueResponse(3, { server_time: deviceMs / 1000 + 3600 }));
		await createLiveContent(deps).check();
		expect(serverNow() - deviceMs).toBeGreaterThan(3_590_000);
		expect(serverNow() - deviceMs).toBeLessThan(3_610_000);
	});
});

describe("triggers", () => {
	it("checks when the page becomes visible and every ten minutes", async () => {
		vi.useFakeTimers();
		const target = new EventTarget() as unknown as Document;
		let visibility: DocumentVisibilityState = "hidden";
		Object.defineProperty(target, "visibilityState", { get: () => visibility });
		const { deps, fetchMock } = harness({ visibilityTarget: target });
		const live = createLiveContent(deps);
		const stop = live.start();

		target.dispatchEvent(new Event("visibilitychange"));
		expect(fetchMock).not.toHaveBeenCalled();

		visibility = "visible";
		target.dispatchEvent(new Event("visibilitychange"));
		await vi.advanceTimersByTimeAsync(0);
		expect(fetchMock).toHaveBeenCalledTimes(1);

		await vi.advanceTimersByTimeAsync(10 * 60 * 1000);
		expect(fetchMock).toHaveBeenCalledTimes(2);

		stop();
		await vi.advanceTimersByTimeAsync(10 * 60 * 1000);
		target.dispatchEvent(new Event("visibilitychange"));
		expect(fetchMock).toHaveBeenCalledTimes(2);
	});
});
