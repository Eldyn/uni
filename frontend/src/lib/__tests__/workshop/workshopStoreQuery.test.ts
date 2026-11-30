// The list query: sort, tag, search and scope leave the store as query
// parameters, the facets come back from the server, and an old slow answer
// never replaces a newer one.

import { beforeEach, describe, expect, it, vi } from "vitest";
import {
	StoreWorkshop,
	defaultWorkshopQuery,
	workshopQueryString
} from "$stores/workshopStore.svelte";

global.fetch = vi.fn();

function row(modId: string, name: string) {
	return {
		mod_id: modId,
		version: "1.0.0",
		visibility: "public",
		status: "published",
		bundle_bytes: 10,
		updated_s: 1,
		published_s: 1,
		entitlement_required: false,
		owned: false,
		name
	};
}

function reply(items: unknown[], tags: { tag: string; count: number }[] = []): Response {
	return new Response(
		JSON.stringify({
			schema: 2,
			total: items.length,
			page: 1,
			page_size: Math.max(1, items.length),
			facets: { tags },
			items
		}),
		{ status: 200 }
	);
}

function urlOf(call: number): string {
	return String(vi.mocked(fetch).mock.calls[call][0]);
}

describe("workshopQueryString", () => {
	it("always names scope and sort, and leaves out empty tag and search", () => {
		expect(workshopQueryString(defaultWorkshopQuery())).toBe(
			"scope=browse&sort=updated&page_size=24"
		);
		expect(workshopQueryString(defaultWorkshopQuery("mine"))).toBe(
			"scope=mine&sort=updated&page_size=24"
		);
	});

	it("encodes a tag and a trimmed search", () => {
		expect(
			workshopQueryString({ scope: "browse", sort: "name", tag: "cards", q: "  bomb & co " })
		).toBe("scope=browse&sort=name&tag=cards&q=bomb+%26+co");
	});

	it("sends the range only with the popular sort", () => {
		const popular = { ...defaultWorkshopQuery(), sort: "popular", range: "month" } as const;
		expect(workshopQueryString(popular)).toContain("range=month");
		expect(workshopQueryString({ ...popular, sort: "updated" })).not.toContain("range=");
	});

	it("sends the page only above the first one", () => {
		expect(workshopQueryString({ ...defaultWorkshopQuery(), page: 2 })).toBe(
			"scope=browse&sort=updated&page=2&page_size=24"
		);
	});
});

describe("StoreWorkshop list query", () => {
	let store: StoreWorkshop;

	beforeEach(() => {
		vi.resetAllMocks();
		store = new StoreWorkshop();
	});

	it("sends sort, tag and search to the server", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(reply([row("a:b", "Bomb")]));
		await store.listWorkshopMods({ scope: "browse", sort: "newest", tag: "chaos", q: "bomb" });
		expect(urlOf(0)).toBe("/workshop/mods?scope=browse&sort=newest&tag=chaos&q=bomb");
	});

	it("asks for the caller's own rows in Your files", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(reply([]));
		await store.listWorkshopMods(defaultWorkshopQuery("mine"));
		expect(urlOf(0)).toBe("/workshop/mods?scope=mine&sort=updated&page_size=24");
	});

	it("keeps the old unfiltered call when it gets no query", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(reply([]));
		await store.listWorkshopMods();
		expect(urlOf(0)).toBe("/workshop/mods");
	});

	it("reads the tag facets the server counted", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			reply([row("a:b", "Bomb")], [{ tag: "cards", count: 2 }])
		);
		await store.listWorkshopMods(defaultWorkshopQuery());
		expect(store.tags).toEqual([{ tag: "cards", count: 2 }]);
	});

	it("reads a reply with no facets as none", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			new Response(JSON.stringify({ schema: 2, items: [row("a:b", "Bomb")] }), { status: 200 })
		);
		await store.listWorkshopMods(defaultWorkshopQuery());
		expect(store.tags).toEqual([]);
	});

	it("lets only the newest call write, even when an older one answers last", async () => {
		let releaseOld: (value: Response) => void = () => {};
		vi.mocked(fetch)
			.mockImplementationOnce(() => new Promise<Response>((resolve) => (releaseOld = resolve)))
			.mockResolvedValueOnce(reply([row("new:one", "New")]));

		const old = store.listWorkshopMods({ ...defaultWorkshopQuery(), q: "o" });
		await store.listWorkshopMods({ ...defaultWorkshopQuery(), q: "ol" });
		expect(store.mods.map((mod) => mod.mod_id)).toEqual(["new:one"]);

		releaseOld(reply([row("old:one", "Old")]));
		await old;
		expect(store.mods.map((mod) => mod.mod_id)).toEqual(["new:one"]);
	});

	it("keeps the last good rows when a refresh fails", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(reply([row("a:b", "Bomb")]));
		await store.listWorkshopMods(defaultWorkshopQuery());
		vi.mocked(fetch).mockRejectedValueOnce(new Error("down"));
		await store.listWorkshopMods(defaultWorkshopQuery());
		expect(store.status).toBe("error");
		expect(store.failure?.code).toBe("network");
		expect(store.mods).toHaveLength(1);
	});

	it("loads the strip from the approved scope, newest first, six at most", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			reply(Array.from({ length: 9 }, (_, index) => row(`a:m${index}`, `M${index}`)))
		);
		await store.loadWorkshopStrip();
		expect(urlOf(0)).toBe("/workshop/mods?scope=browse&sort=updated&page_size=6");
		expect(store.strip).toHaveLength(6);
		// INFO: the strip never touches the grid's rows or status.
		expect(store.mods).toEqual([]);
		expect(store.status).toBe("idle");
	});

	it("leaves the strip empty when its call fails", async () => {
		vi.mocked(fetch).mockRejectedValueOnce(new Error("down"));
		await store.loadWorkshopStrip();
		expect(store.strip).toEqual([]);
	});
});

describe("StoreWorkshop paging", () => {
	let store: StoreWorkshop;

	beforeEach(() => {
		vi.resetAllMocks();
		store = new StoreWorkshop();
	});

	function pagedReply(items: unknown[], total: number, page: number, pageSize: number): Response {
		return new Response(JSON.stringify({ schema: 2, total, page, page_size: pageSize, items }), {
			status: 200
		});
	}

	it("reads the total and the page the server answered, and counts the pages", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(pagedReply([row("a:b", "Bomb")], 61, 3, 24));
		await store.listWorkshopMods({ ...defaultWorkshopQuery(), page: 3 });
		expect(urlOf(0)).toBe("/workshop/mods?scope=browse&sort=updated&page=3&page_size=24");
		expect(store.total).toBe(61);
		expect(store.page).toBe(3);
		expect(store.pageSize).toBe(24);
		expect(store.pageCount).toBe(3);
	});

	it("reports one page for an empty result", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(pagedReply([], 0, 1, 24));
		await store.listWorkshopMods(defaultWorkshopQuery());
		expect(store.total).toBe(0);
		expect(store.pageCount).toBe(1);
	});

	it("reads an old unpaged reply as one page of every row", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			new Response(JSON.stringify({ schema: 2, items: [row("a:b", "Bomb")] }), { status: 200 })
		);
		await store.listWorkshopMods(defaultWorkshopQuery());
		expect(store.total).toBe(1);
		expect(store.page).toBe(1);
		expect(store.pageCount).toBe(1);
	});

	it("sends the range with the popular sort", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(pagedReply([], 0, 1, 24));
		await store.listWorkshopMods({
			...defaultWorkshopQuery(),
			sort: "popular",
			range: "month"
		});
		expect(urlOf(0)).toBe("/workshop/mods?scope=browse&sort=popular&range=month&page_size=24");
	});

	it("clears the paging fields on reset", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(pagedReply([row("a:b", "Bomb")], 61, 3, 24));
		await store.listWorkshopMods({ ...defaultWorkshopQuery(), page: 3 });
		store.reset();
		expect(store.total).toBe(0);
		expect(store.page).toBe(1);
		expect(store.pageCount).toBe(1);
	});
});

describe("StoreWorkshop featured", () => {
	let store: StoreWorkshop;

	beforeEach(() => {
		vi.resetAllMocks();
		store = new StoreWorkshop();
	});

	it("asks for the most played rows and keeps only those with a player", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			reply([
				{ ...row("a:played", "Played"), players: 12 },
				{ ...row("a:unused", "Unused"), players: 0 },
				{ ...row("a:older", "Older"), players: 3 }
			])
		);
		await store.loadWorkshopFeatured();
		expect(urlOf(0)).toBe("/workshop/mods?scope=browse&sort=players&page_size=4");
		expect(store.featured.map((mod) => mod.mod_id)).toEqual(["a:played", "a:older"]);
	});

	it("leaves the row empty when the call fails or nobody played", async () => {
		vi.mocked(fetch).mockRejectedValueOnce(new Error("down"));
		await store.loadWorkshopFeatured();
		expect(store.featured).toEqual([]);
		// INFO: the row never touches the grid's rows or status.
		expect(store.mods).toEqual([]);
		expect(store.status).toBe("idle");
	});
});
