// The moderation store: queue and preview shapes, the hidden-route 404, the
// action bodies and reply, and the error codes the screen translates.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { StoreWorkshopModeration } from "$stores/workshopModerationStore.svelte";

global.fetch = vi.fn();

function jsonResponse(body: unknown, status = 200): Response {
	return new Response(JSON.stringify(body), { status });
}

const fetchMock = () => fetch as unknown as ReturnType<typeof vi.fn>;

const QUEUE_ROW = {
	mod_id: "eldyn:cards",
	name: "Cards Deluxe",
	author: { username: "eldyn" },
	version: "1.2.0",
	visibility: "public",
	status: "draft",
	bundle_bytes: 2048,
	created_s: 1_759_000_000,
	updated_s: 1_760_000_000,
	update: false
};

const PREVIEW = {
	...QUEUE_ROW,
	summary: "A card pack.",
	description_md: "A pack.",
	credits: null,
	tags: ["cards"],
	published_s: 0,
	needs_identity: false,
	art: {
		available: true,
		capsule_url: "/workshop/mods/eldyn:cards/art/" + "a".repeat(64),
		gallery_urls: []
	},
	versions: [{ version: "1.2.0", bundle_hash: "a".repeat(64), bundle_bytes: 2048, created_s: 1 }]
};

describe("StoreWorkshopModeration", () => {
	let store: StoreWorkshopModeration;

	beforeEach(() => {
		fetchMock().mockReset();
		store = new StoreWorkshopModeration();
	});

	it("reads the queue row and keeps the paging the server sent", async () => {
		fetchMock().mockResolvedValue(
			jsonResponse({ items: [QUEUE_ROW], page: 2, page_size: 20, total: 21 })
		);

		const result = await store.listQueue(2);

		expect(result.ok).toBe(true);
		if (!result.ok) return;
		expect(result.data).toMatchObject({ page: 2, page_size: 20, total: 21 });
		expect(result.data.items[0]).toEqual({
			mod_id: "eldyn:cards",
			name: "Cards Deluxe",
			author: "eldyn",
			version: "1.2.0",
			visibility: "public",
			status: "draft",
			bundle_bytes: 2048,
			created_s: 1_759_000_000,
			updated_s: 1_760_000_000,
			update: false
		});
		expect(fetchMock().mock.calls[0]![0]).toBe("/workshop/moderation/queue?page=2&page_size=20");
	});

	it("keeps a null author and the update flag", async () => {
		fetchMock().mockResolvedValue(
			jsonResponse({
				items: [{ ...QUEUE_ROW, author: null, update: true }],
				page: 1,
				page_size: 20,
				total: 1
			})
		);

		const result = await store.listQueue(1);

		if (!result.ok) throw new Error("expected the queue to read");
		expect(result.data.items[0]).toMatchObject({ author: null, update: true });
	});

	it("refuses a queue reply that omits the paging fields", async () => {
		fetchMock().mockResolvedValue(jsonResponse({ items: [] }));

		const result = await store.listQueue(1);

		expect(result).toMatchObject({ ok: false, code: "server" });
	});

	it("refuses an unknown status word instead of guessing one", async () => {
		fetchMock().mockResolvedValue(
			jsonResponse({
				items: [{ ...QUEUE_ROW, status: "approved" }],
				page: 1,
				page_size: 20,
				total: 1
			})
		);

		const result = await store.listQueue(1);

		expect(result).toMatchObject({ ok: false, code: "server" });
	});

	it("turns the bare 404 into not_available and denies the tab", async () => {
		fetchMock().mockResolvedValue(new Response("", { status: 404 }));

		const allowed = await store.probeOperator();

		expect(allowed).toBe(false);
		expect(store.operator).toBe(false);
	});

	it("turns the operator's disabled 404 into not_available", async () => {
		fetchMock().mockResolvedValue(jsonResponse({ error: "disabled" }, 404));

		const allowed = await store.probeOperator();

		expect(allowed).toBe(false);
		expect(store.operator).toBe(false);
	});

	it("reads the nested preview shape", async () => {
		fetchMock().mockResolvedValue(jsonResponse(PREVIEW));

		const result = await store.getPreview("eldyn:cards");

		if (!result.ok) throw new Error("expected the preview to read");
		expect(result.data.description_md).toBe("A pack.");
		expect(result.data.art).toEqual({
			available: true,
			capsule_url: "/workshop/mods/eldyn:cards/art/" + "a".repeat(64),
			gallery_urls: []
		});
		expect(result.data.versions[0]).toEqual({
			version: "1.2.0",
			bundle_hash: "a".repeat(64),
			bundle_bytes: 2048,
			created_s: 1
		});
		expect(fetchMock().mock.calls[0]![0]).toBe("/workshop/moderation/items/eldyn%3Acards");
	});

	it("keeps the art the server sent and never builds one", async () => {
		fetchMock().mockResolvedValue(
			jsonResponse({
				...PREVIEW,
				art: { available: false, capsule_url: null, gallery_urls: [] }
			})
		);

		const result = await store.getPreview("eldyn:cards");

		if (!result.ok) throw new Error("expected the preview to read");
		expect(result.data.art.available).toBe(false);
		expect(result.data.art.capsule_url).toBeNull();
	});

	it("approves with an empty body and reads the new status", async () => {
		fetchMock().mockResolvedValue(
			jsonResponse({ mod_id: "eldyn:cards", action: "approve", status: "published" })
		);

		const result = await store.approve("eldyn:cards");

		expect(result).toEqual({
			ok: true,
			data: { mod_id: "eldyn:cards", action: "approve", status: "published" }
		});
		const [url, init] = fetchMock().mock.calls[0]!;
		expect(url).toBe("/workshop/moderation/items/eldyn%3Acards/approve");
		expect(init.method).toBe("POST");
		expect(JSON.parse(init.body)).toEqual({});
	});

	it("sends the trimmed reason on reject and takedown", async () => {
		fetchMock().mockResolvedValue(
			jsonResponse({ mod_id: "eldyn:cards", action: "reject", status: "rejected" })
		);

		await store.reject("eldyn:cards", "  stolen art  ");
		await store.takedown("eldyn:cards", "broken rules");

		const rejectBody = JSON.parse(fetchMock().mock.calls[0]![1].body);
		const takedownBody = JSON.parse(fetchMock().mock.calls[1]![1].body);
		expect(rejectBody).toEqual({ reason: "stolen art" });
		expect(takedownBody).toEqual({ reason: "broken rules" });
		expect(fetchMock().mock.calls[1]![0]).toBe("/workshop/moderation/items/eldyn%3Acards/takedown");
	});

	it("maps the controller's reason codes and the store's statuses", async () => {
		fetchMock().mockResolvedValue(jsonResponse({ error: "reason_required" }, 400));
		expect(await store.reject("eldyn:cards", "")).toMatchObject({
			ok: false,
			code: "reason_required",
			status: 400
		});

		fetchMock().mockResolvedValue(jsonResponse({ error: "reason_too_long" }, 400));
		expect(await store.reject("eldyn:cards", "x")).toMatchObject({
			ok: false,
			code: "reason_invalid",
			status: 400
		});

		fetchMock().mockResolvedValue(jsonResponse({ error: "moderation" }, 409));
		expect(await store.approve("eldyn:cards")).toMatchObject({
			ok: false,
			code: "conflict",
			status: 409
		});

		fetchMock().mockResolvedValue(jsonResponse({ error: "moderation" }, 422));
		expect(await store.reject("eldyn:cards", "x")).toMatchObject({
			ok: false,
			code: "reason_invalid",
			status: 422
		});
	});

	it("calls a later 404 a missing item once a request has succeeded", async () => {
		fetchMock().mockResolvedValue(jsonResponse({ items: [], page: 1, page_size: 20, total: 0 }));
		await store.listQueue(1);

		fetchMock().mockResolvedValue(new Response("", { status: 404 }));
		const result = await store.getPreview("eldyn:cards");

		expect(result).toMatchObject({ ok: false, code: "not_found", status: 404 });
	});

	it("reports a network failure without a server answer", async () => {
		fetchMock().mockRejectedValue(new Error("offline"));

		const result = await store.listQueue(1);

		expect(result).toMatchObject({ ok: false, code: "network" });
	});
});
