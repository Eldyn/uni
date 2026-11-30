// The moderation store: queue and preview normalisation, the hidden-route
// 404, the action bodies and the error codes the screen translates.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { StoreWorkshopModeration } from "$stores/workshopModerationStore.svelte";

global.fetch = vi.fn();

function jsonResponse(body: unknown, status = 200): Response {
	return new Response(JSON.stringify(body), { status });
}

const fetchMock = () => fetch as unknown as ReturnType<typeof vi.fn>;

describe("StoreWorkshopModeration", () => {
	let store: StoreWorkshopModeration;

	beforeEach(() => {
		fetchMock().mockReset();
		store = new StoreWorkshopModeration();
	});

	it("reads the queue, maps the status and keeps paging", async () => {
		fetchMock().mockResolvedValue(
			jsonResponse({
				items: [
					{
						mod_id: "eldyn:cards",
						name: "Cards Deluxe",
						author: { username: "eldyn" },
						version: "1.2.0",
						updated_s: 1_760_000_000,
						status: "draft"
					}
				],
				page: 2,
				page_size: 20,
				total: 21
			})
		);

		const result = await store.listQueue(2);

		expect(result.ok).toBe(true);
		if (!result.ok) return;
		expect(result.data.page).toBe(2);
		expect(result.data.total).toBe(21);
		expect(result.data.items[0]).toMatchObject({
			mod_id: "eldyn:cards",
			name: "Cards Deluxe",
			author: "eldyn",
			version: "1.2.0",
			status: "pending"
		});
		expect(fetchMock().mock.calls[0]![0]).toBe("/workshop/moderation/queue?page=2&page_size=20");
	});

	it("falls back to the mod id when a row has no name and reads the mods key", async () => {
		fetchMock().mockResolvedValue(
			jsonResponse({
				mods: [{ mod_id: "rival:boards", status: "taken_down", author: "rival" }]
			})
		);

		const result = await store.listQueue(1);

		if (!result.ok) throw new Error("expected the queue to read");
		expect(result.data.items[0]).toMatchObject({
			name: "rival:boards",
			author: "rival",
			status: "taken_down",
			version: ""
		});
	});

	it("turns the hidden-route 404 into not_available and denies the tab", async () => {
		fetchMock().mockResolvedValue(new Response("", { status: 404 }));

		const allowed = await store.probeOperator();

		expect(allowed).toBe(false);
		expect(store.operator).toBe(false);
	});

	it("reads a preview and marks art availability", async () => {
		fetchMock().mockResolvedValue(
			jsonResponse({
				mod_id: "eldyn:cards",
				name: "Cards Deluxe",
				author: { username: "eldyn" },
				version: "2.0.0",
				status: "pending",
				updated_s: 1_760_000_000,
				description_md: "A pack.",
				art_url: "/workshop/assets/abc",
				bundle_bytes: 2048,
				versions: [{ version: "2.0.0", status: "pending", bundle_bytes: 2048, created_s: 1 }]
			})
		);

		const result = await store.getPreview("eldyn:cards");

		if (!result.ok) throw new Error("expected the preview to read");
		expect(result.data.description).toBe("A pack.");
		expect(result.data.art_available).toBe(true);
		expect(result.data.versions[0]!.status).toBe("pending");
	});

	it("builds the art URL from a capsule hash when the reply sends no URL", async () => {
		fetchMock().mockResolvedValue(
			jsonResponse({ mod_id: "eldyn:cards", capsule_hash: "a".repeat(64) })
		);

		const result = await store.getPreview("eldyn:cards");

		if (!result.ok) throw new Error("expected the preview to read");
		expect(result.data.art_url).toBe(`/workshop/assets/${"a".repeat(64)}`);
		expect(result.data.art_available).toBe(true);
	});

	it("approves with an empty body on the item's route", async () => {
		fetchMock().mockResolvedValue(jsonResponse({}, 200));

		const result = await store.approve("eldyn:cards");

		expect(result.ok).toBe(true);
		const [url, init] = fetchMock().mock.calls[0]!;
		expect(url).toBe("/workshop/moderation/items/eldyn%3Acards/approve");
		expect(init.method).toBe("POST");
		expect(JSON.parse(init.body)).toEqual({});
	});

	it("sends the trimmed reason on reject and takedown", async () => {
		fetchMock().mockResolvedValue(jsonResponse({}, 200));

		await store.reject("eldyn:cards", "  stolen art  ");
		await store.takedown("eldyn:cards", "broken rules");

		const rejectBody = JSON.parse(fetchMock().mock.calls[0]![1].body);
		const takedownBody = JSON.parse(fetchMock().mock.calls[1]![1].body);
		expect(rejectBody).toEqual({ reason: "stolen art" });
		expect(takedownBody).toEqual({ reason: "broken rules" });
		expect(fetchMock().mock.calls[1]![0]).toBe(
			"/workshop/moderation/items/eldyn%3Acards/takedown"
		);
	});

	it("maps the server's reason and conflict codes", async () => {
		fetchMock().mockResolvedValue(jsonResponse({ error: "reason_required" }, 400));
		const missing = await store.reject("eldyn:cards", "");
		expect(missing).toMatchObject({ ok: false, code: "reason_required" });

		fetchMock().mockResolvedValue(jsonResponse({ error: "wrong_status" }, 409));
		const stale = await store.approve("eldyn:cards");
		expect(stale).toMatchObject({ ok: false, code: "conflict" });
	});

	it("calls a later 404 a missing item once a request has succeeded", async () => {
		fetchMock().mockResolvedValue(jsonResponse({ items: [], page: 1, page_size: 20 }));
		await store.listQueue(1);

		fetchMock().mockResolvedValue(new Response("", { status: 404 }));
		const result = await store.getPreview("eldyn:cards");

		expect(result).toMatchObject({ ok: false, code: "not_found" });
	});

	it("reports a network failure without a server answer", async () => {
		fetchMock().mockRejectedValue(new Error("offline"));

		const result = await store.listQueue(1);

		expect(result).toMatchObject({ ok: false, code: "network" });
	});
});
