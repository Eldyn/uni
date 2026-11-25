// Sharing a deck from the detail screen sends one mint request and reloads
// the deck once. The reload must not unmount the open dialog, or the
// remounted dialog mints again and the screen flickers until the server
// answers 429.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor } from "@testing-library/svelte";
import DeckDetail from "$components/decks/DeckDetail.svelte";
import type { DeckBaseDeck, DeckRow, DeckSlots } from "$stores/decksStore.svelte";

const store = vi.hoisted(() => ({
	getDeck: vi.fn(),
	getDeckByCode: vi.fn(),
	copyDeck: vi.fn(),
	copySharedDeck: vi.fn(),
	deleteDeck: vi.fn(),
	loadBaseDecks: vi.fn(),
	loadSlots: vi.fn(),
	mintShareCode: vi.fn(),
	revokeShareCode: vi.fn()
}));

vi.mock("$stores/decksStore.svelte", () => ({
	storeDecks: store,
	newDeckRequestId: () => "req-1"
}));

/** The server's per-IP burst (`RATE_HTTP_BURST`); the 121st request gets a 429. */
const SERVER_BURST = 120;

const DECK: DeckRow = {
	deck_id: 1,
	name: "Chaos Classic",
	description: "Seven-zero stack with a small hand.",
	visibility: "private",
	base_deck: "uni:classic",
	mods: ["uni", "seven_zero"],
	overrides: { cards: {}, settings: {} },
	copy_of: null,
	shared: false,
	owned: true,
	owner: "eldyn",
	availability: { ok: true, missing_mods: [] },
	created_s: 1_760_000_000,
	updated_s: 1_760_000_100
};

const BASE: DeckBaseDeck = {
	id: "classic",
	name: "Classic",
	namespace: "uni",
	mods: ["uni"],
	cards: { "uni:blue": 20 },
	settings: {},
	valid: true,
	setting_decls: []
};

const SLOTS: DeckSlots = {
	used: 1,
	available: 2,
	slots: 3,
	max_slots: 5,
	next_price: 100,
	card_limit: 1024
};

describe("DeckDetail share flow", () => {
	let serverShared = false;
	let requests: Record<string, number>;

	beforeEach(() => {
		vi.resetAllMocks();
		serverShared = false;
		requests = { getDeck: 0, mint: 0 };
		store.loadBaseDecks.mockResolvedValue({ ok: true, data: [BASE] });
		store.loadSlots.mockResolvedValue({ ok: true, data: SLOTS });
		store.getDeck.mockImplementation(async () => {
			requests.getDeck += 1;
			return { ok: true, data: { ...DECK, shared: serverShared } };
		});
		store.mintShareCode.mockImplementation(async () => {
			requests.mint += 1;
			if (requests.mint > SERVER_BURST) {
				return { ok: false, code: "rate_limited", detail: "", status: 429 };
			}
			serverShared = true;
			return { ok: true, data: { deck_id: 1, share_code: "ABCD2345", shared: true } };
		});
	});

	it("mints once and reloads the deck once per share", async () => {
		render(DeckDetail, {
			deckId: 1,
			onback: () => {},
			onedit: () => {},
			ondeleted: () => {},
			oncopied: () => {}
		});
		await waitFor(() => expect(screen.getByText("Chaos Classic")).toBeInTheDocument());

		await fireEvent.click(screen.getByRole("button", { name: "Share" }));
		await fireEvent.click(screen.getByRole("button", { name: "Create share code" }));
		await waitFor(() => expect(requests.mint).toBeGreaterThan(0));
		await new Promise((resolve) => setTimeout(resolve, 300));

		expect(requests.mint).toBe(1);
		expect(requests.getDeck).toBe(2);
		expect(screen.getByText("ABCD2345")).toBeInTheDocument();
	});
});
