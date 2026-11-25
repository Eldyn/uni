// The Decks store: request shapes for every route, the exact not-found body,
// missing-mod ids, rate limiting, the unlock body and the slot reload.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { StoreDecks, newDeckRequestId } from "$stores/decksStore.svelte";
import type { DeckBaseDeck, DeckModRow, DeckPayload, DeckRow } from "$stores/decksStore.svelte";

global.fetch = vi.fn();

const DECK: DeckRow = {
	deck_id: 7,
	name: "Chaos Classic",
	description: "Seven-zero stack.",
	visibility: "private",
	base_deck: "uni:classic",
	mods: ["uni", "seven_zero"],
	overrides: { cards: { "uni:seven": 4 }, settings: {} },
	copy_of: null,
	shared: false,
	owned: true,
	owner: "eldyn",
	availability: { ok: true, missing_mods: [] },
	created_s: 1_760_000_000,
	updated_s: 1_760_000_100
};

function jsonResponse(body: unknown, status = 200, headers: Record<string, string> = {}): Response {
	return new Response(JSON.stringify(body), { status, headers });
}

function deferred<T>() {
	let resolve!: (value: T) => void;
	const promise = new Promise<T>((done) => {
		resolve = done;
	});
	return { promise, resolve };
}

function lastCall(): [string, RequestInit | undefined] {
	const call = vi.mocked(fetch).mock.calls.at(-1);
	if (!call) throw new Error("fetch was not called");
	return [String(call[0]), call[1] as RequestInit | undefined];
}

describe("StoreDecks", () => {
	let store: StoreDecks;

	beforeEach(() => {
		vi.resetAllMocks();
		store = new StoreDecks();
	});

	it("drops a slow old list answer that arrives after a newer one", async () => {
		const older = DECK;
		const newer = { ...DECK, deck_id: 8, name: "Newer" };
		let resolveOlder: (res: Response) => void = () => {};
		vi.mocked(fetch)
			.mockReturnValueOnce(new Promise<Response>((resolve) => (resolveOlder = resolve)))
			.mockResolvedValueOnce(jsonResponse({ decks: [newer], total: 1 }));

		const first = store.listDecks({ scope: "own", offset: 0 });
		await store.listDecks({ scope: "public", offset: 0 });
		resolveOlder(jsonResponse({ decks: [older], total: 40 }));
		await first;

		expect(store.decks).toEqual([newer]);
		expect(store.total).toBe(1);
		expect(store.offset).toBe(0);
	});

	it("loads every page for the lobby without touching the browse state", async () => {
		const rows = (from: number, count: number) =>
			Array.from({ length: count }, (_, i) => ({ ...DECK, deck_id: from + i }));
		vi.mocked(fetch)
			.mockResolvedValueOnce(jsonResponse({ decks: rows(1, 100), total: 150 }))
			// INFO: the server reports the total on the first page only.
			.mockResolvedValueOnce(jsonResponse({ decks: rows(101, 50) }))
			.mockResolvedValueOnce(jsonResponse({ decks: [], total: 0 }))
			.mockResolvedValueOnce(jsonResponse({ decks: [], total: 0 }));

		const result = await store.loadAllDecks();

		expect(result.ok && result.data.length).toBe(150);
		expect(vi.mocked(fetch).mock.calls.map((call) => String(call[0]))).toEqual([
			"/decks?scope=own&limit=100&offset=0",
			"/decks?scope=own&limit=100&offset=100",
			"/decks?scope=friends&limit=100&offset=0",
			"/decks?scope=public&limit=100&offset=0"
		]);
		expect(store.decks).toEqual([]);
		expect(store.total).toBe(0);
		expect(store.status).toBe("idle");
	});

	it("drops a row a moving page repeats and advances past it", async () => {
		const rows = (from: number, count: number) =>
			Array.from({ length: count }, (_, i) => ({ ...DECK, deck_id: from + i }));
		vi.mocked(fetch)
			// INFO: the second own page repeats deck 100, the last row of page 1.
			.mockResolvedValueOnce(jsonResponse({ decks: rows(1, 100), total: 101 }))
			.mockResolvedValueOnce(jsonResponse({ decks: rows(100, 2) }))
			.mockResolvedValueOnce(jsonResponse({ decks: rows(500, 1), total: 1 }))
			.mockResolvedValueOnce(jsonResponse({ decks: [], total: 0 }));

		const result = await store.loadAllDecks();

		const ids = result.ok ? result.data.map((row) => row.deck_id) : [];
		expect(ids).toEqual([...rows(1, 100).map((row) => row.deck_id), 101, 500]);
		expect(new Set(ids).size).toBe(ids.length);
		expect(vi.mocked(fetch).mock.calls.map((call) => String(call[0]))).toEqual([
			"/decks?scope=own&limit=100&offset=0",
			"/decks?scope=own&limit=100&offset=100",
			"/decks?scope=friends&limit=100&offset=0",
			"/decks?scope=public&limit=100&offset=0"
		]);
	});

	it("lists the visible decks with the largest page", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(jsonResponse({ decks: [DECK], total: 1 }));

		const result = await store.listDecks();

		const [url, init] = lastCall();
		expect(url).toBe("/decks?limit=100&offset=0");
		expect(init?.method).toBe("GET");
		expect(init?.credentials).toBe("include");
		expect(result).toEqual({ ok: true, data: [DECK] });
		expect(store.decks).toEqual([DECK]);
		expect(store.total).toBe(1);
		expect(store.status).toBe("ready");
		expect(store.available).toBe(true);
	});

	it("sends the scope, search, visibility and page and keeps the total", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(jsonResponse({ decks: [DECK], total: 120 }));

		await store.listDecks({
			scope: "public",
			query: "chaos & co",
			visibility: "public",
			limit: 20,
			offset: 40
		});

		const [url] = lastCall();
		const params = new URL(url, "http://uni.test").searchParams;
		expect(params.get("scope")).toBe("public");
		expect(params.get("q")).toBe("chaos & co");
		expect(params.get("visibility")).toBe("public");
		expect(params.get("limit")).toBe("20");
		expect(params.get("offset")).toBe("40");
		expect(store.total).toBe(120);
		expect(store.pageSize).toBe(20);
		expect(store.offset).toBe(40);
	});

	it("omits an empty search and falls back to the row count without a total", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(jsonResponse({ decks: [DECK] }));

		await store.listDecks({ query: "   " });

		expect(new URL(lastCall()[0], "http://uni.test").searchParams.has("q")).toBe(false);
		expect(store.total).toBe(1);
	});

	it("keeps the first page's total when a later page omits it", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(jsonResponse({ decks: [DECK], total: 150 }));

		await store.listDecks({ scope: "own", offset: 0 });

		vi.mocked(fetch).mockResolvedValueOnce(jsonResponse({ decks: [DECK] }));

		await store.listDecks({ scope: "own", offset: 100 });

		expect(store.total).toBe(150);
		expect(store.offset).toBe(100);
	});

	it("empties the page on a scope change and keeps it on the next page", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(jsonResponse({ decks: [DECK], total: 60 }));
		await store.listDecks({ scope: "own", offset: 0 });

		const sameScope = deferred<Response>();
		vi.mocked(fetch).mockReturnValueOnce(sameScope.promise);
		const page = store.listDecks({ scope: "own", offset: 50 });

		expect(store.decks).toEqual([DECK]);
		expect(store.status).toBe("ready");
		sameScope.resolve(jsonResponse({ decks: [] }));
		await page;

		const otherScope = deferred<Response>();
		vi.mocked(fetch).mockReturnValueOnce(otherScope.promise);
		const switched = store.listDecks({ scope: "friends", offset: 0 });

		expect(store.decks).toEqual([]);
		expect(store.total).toBe(0);
		expect(store.status).toBe("loading");

		otherScope.resolve(jsonResponse({ decks: [{ ...DECK, deck_id: 9 }], total: 1 }));
		await switched;
		expect(store.decks.map((row) => row.deck_id)).toEqual([9]);
		expect(store.total).toBe(1);
	});

	it("reports an expired session as unauthorized", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			jsonResponse({ error: "unauthorised", detail: "a session is required" }, 401)
		);

		const result = await store.listDecks();

		expect(result.ok).toBe(false);
		expect(store.status).toBe("unauthorized");
	});

	it("keeps the feature-off 404 distinct from a missing deck", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(new Response(null, { status: 404 }));

		const result = await store.getDeck(7);

		expect(result.ok).toBe(false);
		if (!result.ok) expect(result.code).toBe("unavailable");
		expect(store.available).toBe(false);
	});

	it("reads a deck and its code-shared twin from their routes", async () => {
		vi.mocked(fetch)
			.mockResolvedValueOnce(jsonResponse({ deck: DECK }))
			.mockResolvedValueOnce(jsonResponse({ deck: { ...DECK, owned: false } }));

		await store.getDeck(7);
		expect(lastCall()[0]).toBe("/decks/7");

		const shared = await store.getDeckByCode("ABCD2345");
		expect(lastCall()[0]).toBe("/decks/shared/ABCD2345");
		expect(shared.ok).toBe(true);
		if (shared.ok) expect(shared.data.owned).toBe(false);
	});

	it("copies an owned deck and a code-shared deck with POST", async () => {
		vi.mocked(fetch)
			.mockResolvedValueOnce(jsonResponse({ deck: { ...DECK, deck_id: 8 } }))
			.mockResolvedValueOnce(jsonResponse({ deck: { ...DECK, deck_id: 9, owned: true } }));

		const first = await store.copyDeck(7);
		expect(lastCall()[0]).toBe("/decks/7/copy");
		expect(lastCall()[1]?.method).toBe("POST");
		expect(first.ok && first.data.deck_id).toBe(8);

		const second = await store.copySharedDeck("ABCD2345");
		expect(lastCall()[0]).toBe("/decks/shared/ABCD2345/copy");
		expect(second.ok && second.data.deck_id).toBe(9);
	});

	it("answers a hidden deck with the server's exact not-found body", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			jsonResponse({ error: "not_found", detail: "deck not found" }, 404)
		);

		const result = await store.getDeck(7);

		expect(result).toEqual({
			ok: false,
			code: "not_found",
			detail: "deck not found",
			status: 404
		});
	});

	it("keeps the missing mod ids of a refused copy", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			jsonResponse(
				{
					error: "missing_mods",
					detail: "the deck needs mods this account does not own",
					missing_mods: ["seven_zero", "draw_stacking"]
				},
				403
			)
		);

		const result = await store.copyDeck(7);

		expect(result.ok).toBe(false);
		if (!result.ok) {
			expect(result.code).toBe("missing_mods");
			expect(result.missing_mods).toEqual(["seven_zero", "draw_stacking"]);
		}
	});

	it("maps a full slot set and a refused payment", async () => {
		vi.mocked(fetch)
			.mockResolvedValueOnce(jsonResponse({ error: "slots_full", detail: "" }, 409))
			.mockResolvedValueOnce(jsonResponse({ error: "insufficient_cash", detail: "" }, 402));

		const full = await store.copyDeck(7);
		const paid = await store.unlockSlot("req-1");

		expect(full.ok).toBe(false);
		if (!full.ok) expect(full.code).toBe("slots_full");
		expect(paid.ok).toBe(false);
		if (!paid.ok) expect(paid.code).toBe("insufficient_cash");
	});

	it("reads the Retry-After seconds of a 429", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			jsonResponse({ error: "rate_limited", detail: "" }, 429, { "Retry-After": "12" })
		);

		const result = await store.getDeckByCode("ABCD2345");

		expect(result.ok).toBe(false);
		if (!result.ok) {
			expect(result.code).toBe("rate_limited");
			expect(result.retry_after_s).toBe(12);
		}
	});

	it("reports an unlock route that is not there yet", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			jsonResponse({ error: "not_implemented", detail: "" }, 501)
		);

		const result = await store.unlockSlot("req-1");

		expect(result.ok).toBe(false);
		if (!result.ok) expect(result.code).toBe("unavailable");
	});

	it("loads the slot counter and sends the unlock request id", async () => {
		vi.mocked(fetch)
			.mockResolvedValueOnce(
				jsonResponse({
					used: 2,
					available: 1,
					slots: 3,
					max_slots: 5,
					next_price: 100,
					card_limit: 1024
				})
			)
			.mockResolvedValueOnce(jsonResponse({}))
			.mockResolvedValueOnce(
				jsonResponse({
					used: 2,
					available: 2,
					slots: 4,
					max_slots: 5,
					next_price: 200,
					card_limit: 1024
				})
			);

		const slots = await store.loadSlots();
		expect(lastCall()[0]).toBe("/decks/slots");
		expect(slots.ok && slots.data.next_price).toBe(100);
		expect(slots.ok && slots.data.card_limit).toBe(1024);
		expect(store.slots?.card_limit).toBe(1024);

		const unlocked = await store.unlockSlot("req-42");
		const [url, init] = lastCall();
		expect(url).toBe("/decks/slots");
		expect(init?.method).toBe("GET");
		expect(unlocked.ok).toBe(true);
		expect(store.slots?.slots).toBe(4);

		const unlockCall = vi.mocked(fetch).mock.calls[1];
		expect(unlockCall[0]).toBe("/decks/slots/unlock");
		expect(unlockCall[1]?.method).toBe("POST");
		expect(unlockCall[1]?.body).toBe(JSON.stringify({ request_id: "req-42" }));
		// INFO: the route reads the retry key from the header, not the body.
		expect((unlockCall[1]?.headers as Record<string, string>)["X-Request-Id"]).toBe("req-42");
	});

	it("leaves the card limit null when an older server omits it", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			jsonResponse({ used: 1, available: 2, slots: 3, max_slots: 5, next_price: 100 })
		);

		const result = await store.loadSlots();

		expect(result.ok).toBe(true);
		expect(store.slots?.card_limit).toBeNull();
	});

	it("mints, revokes and deletes through their methods", async () => {
		vi.mocked(fetch)
			.mockResolvedValueOnce(jsonResponse({ deck_id: 7, share_code: "ABCD2345", shared: true }))
			.mockResolvedValueOnce(jsonResponse({ deck_id: 7, shared: false }))
			.mockResolvedValueOnce(jsonResponse({ deck_id: 7, deleted: true }));

		const share = await store.mintShareCode(7);
		expect(lastCall()[0]).toBe("/decks/7/share");
		expect(lastCall()[1]?.method).toBe("POST");
		expect(share.ok && share.data.share_code).toBe("ABCD2345");

		await store.revokeShareCode(7);
		expect(lastCall()[0]).toBe("/decks/7/share");
		expect(lastCall()[1]?.method).toBe("DELETE");

		store.decks = [DECK];
		const deleted = await store.deleteDeck(7);
		expect(lastCall()[0]).toBe("/decks/7");
		expect(lastCall()[1]?.method).toBe("DELETE");
		expect(deleted.ok).toBe(true);
		expect(store.decks).toEqual([]);
	});

	it("reads the base deck catalog and the installed mods", async () => {
		const base: DeckBaseDeck = {
			id: "classic",
			name: "Classic",
			namespace: "uni",
			mods: ["uni"],
			cards: { "uni:red": 20 },
			settings: { "uni:starting_cards": 7 },
			valid: true,
			setting_decls: []
		};
		const mods: DeckModRow[] = [
			{ id: "uni", folder: "uni", ok: true },
			{ id: "broken", folder: "broken", ok: false }
		];
		vi.mocked(fetch)
			.mockResolvedValueOnce(jsonResponse({ decks: [base] }))
			.mockResolvedValueOnce(jsonResponse({ mods }));

		const bases = await store.loadBaseDecks();
		expect(lastCall()[0]).toBe("/api/decks");
		expect(bases.ok && bases.data).toEqual([base]);

		const catalog = await store.loadModCatalog();
		expect(lastCall()[0]).toBe("/api/mods");
		expect(catalog.ok && catalog.data).toEqual(mods);
	});

	it("defaults the optional base-deck fields an older server omits", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			jsonResponse({ decks: [{ id: "classic", name: "Classic", namespace: "uni" }] })
		);

		const result = await store.loadBaseDecks();

		expect(result.ok).toBe(true);
		if (result.ok) {
			expect(result.data[0]).toEqual({
				id: "classic",
				name: "Classic",
				namespace: "uni",
				mods: [],
				cards: {},
				settings: {},
				valid: true,
				setting_decls: []
			});
		}
	});

	it("creates a deck with the exact payload and reads the answer", async () => {
		const payload: DeckPayload = {
			name: "Chaos Classic",
			description: "Seven-zero stack.",
			visibility: "private",
			base_deck: "uni:classic",
			mods: ["seven_zero", "uni"],
			overrides: { cards: { "uni:seven": 4 }, settings: { "uni:starting_cards": 9 } }
		};
		vi.mocked(fetch).mockResolvedValueOnce(jsonResponse({ deck: { ...DECK, deck_id: 12 } }, 201));

		const result = await store.createDeck(payload);

		const [url, init] = lastCall();
		expect(url).toBe("/decks");
		expect(init?.method).toBe("POST");
		expect(init?.body).toBe(JSON.stringify(payload));
		expect(result.ok && result.data.deck_id).toBe(12);
	});

	it("updates an owned deck with PUT", async () => {
		const payload: DeckPayload = {
			name: "Renamed",
			description: "",
			visibility: "public",
			base_deck: "uni:classic",
			mods: ["uni"],
			overrides: { cards: {}, settings: {} }
		};
		vi.mocked(fetch).mockResolvedValueOnce(
			jsonResponse({ deck: { ...DECK, name: "Renamed", visibility: "public" } })
		);

		const result = await store.updateDeck(7, payload);

		const [url, init] = lastCall();
		expect(url).toBe("/decks/7");
		expect(init?.method).toBe("PUT");
		expect(init?.body).toBe(JSON.stringify(payload));
		expect(result.ok && result.data.name).toBe("Renamed");
	});

	it("surfaces a 422 card-limit detail as invalid input", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			jsonResponse(
				{ error: "invalid_input", detail: "deck has 2000 cards; the limit is 1024" },
				422
			)
		);

		const result = await store.createDeck({
			name: "Huge",
			description: "",
			visibility: "private",
			base_deck: "uni:classic",
			mods: ["uni"],
			overrides: { cards: {}, settings: {} }
		});

		expect(result).toEqual({
			ok: false,
			code: "invalid_input",
			detail: "deck has 2000 cards; the limit is 1024",
			status: 422
		});
	});

	it("surfaces a 400 card-limit detail as invalid input", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			jsonResponse(
				{ error: "invalid_input", detail: "deck has 2000 cards; the limit is 1024" },
				400
			)
		);

		const result = await store.createDeck({
			name: "Huge",
			description: "",
			visibility: "private",
			base_deck: "uni:classic",
			mods: ["uni"],
			overrides: { cards: {}, settings: {} }
		});

		expect(result).toEqual({
			ok: false,
			code: "invalid_input",
			detail: "deck has 2000 cards; the limit is 1024",
			status: 400
		});
	});

	it("keeps the missing mods of a refused create", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			jsonResponse(
				{
					error: "missing_mods",
					detail: "the deck needs mods this account does not own",
					missing_mods: ["seven_zero"]
				},
				403
			)
		);

		const result = await store.createDeck({
			name: "Needs a mod",
			description: "",
			visibility: "private",
			base_deck: "uni:classic",
			mods: ["uni", "seven_zero"],
			overrides: { cards: {}, settings: {} }
		});

		expect(result.ok).toBe(false);
		if (!result.ok) {
			expect(result.code).toBe("missing_mods");
			expect(result.missing_mods).toEqual(["seven_zero"]);
		}
	});

	it("clears every field on reset", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(jsonResponse({ decks: [DECK] }));
		await store.listDecks();

		store.reset();

		expect(store.decks).toEqual([]);
		expect(store.status).toBe("idle");
		expect(store.failure).toBeNull();
		expect(store.slots).toBeNull();
		expect(store.slotsStatus).toBe("idle");
	});

	it("makes a bounded request id", () => {
		const id = newDeckRequestId();
		expect(id.length).toBeGreaterThan(0);
		expect(id.length).toBeLessThanOrEqual(128);
	});
});
