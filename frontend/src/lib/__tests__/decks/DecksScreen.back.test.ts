// The Decks screen: the back gesture from an open deck closes it and lands on
// the browse list, keeping the screen. A deck's own Back button consumes the
// same entry, so the gesture after it leaves the screen instead of the deck.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen, waitFor } from "@testing-library/svelte";

vi.mock("$components/shop/ShopBackdrop.svelte", () => ({ default: () => null }));
vi.mock("$lib/stores/analytics.svelte", () => ({ storeAnalytics: { track: vi.fn() } }));
vi.mock("$lib/stores/ws.svelte", () => ({ ws: { onOpen: vi.fn() } }));
vi.mock("$lib/stores/game.svelte", () => ({
	storeGame: { state: null, inMatch: false, returnToLobby: vi.fn(), quitMatch: vi.fn() }
}));
vi.mock("$lib/stores/lobby.svelte", () => ({ storeLobby: { isInLobby: false } }));
vi.mock("$stores/auth.svelte", () => ({ storeAuth: { isGuest: false, isLoggedIn: true } }));
vi.mock("$stores/shop.svelte", () => ({
	storeShop: { status: "ready", balance: 0, fetchMine: vi.fn() }
}));
vi.mock("$stores/shopSpace.svelte", () => ({
	storeShopSpace: { remember: vi.fn(), section: "decks" }
}));

const fixtures = vi.hoisted(() => {
	const deck = {
		deck_id: 1,
		name: "Chaos Classic",
		description: "Seven-zero stack.",
		visibility: "private",
		base_deck: "uni:classic",
		mods: ["uni"],
		overrides: { cards: {}, settings: {} },
		copy_of: null,
		shared: false,
		owned: true,
		owner: "eldyn",
		availability: { ok: true, missing_mods: [] },
		created_s: 1_760_000_000,
		updated_s: 1_760_000_100
	};
	const base = {
		id: "classic",
		name: "Classic",
		namespace: "uni",
		mods: ["uni"],
		cards: { "uni:seven": 20 },
		settings: {},
		valid: true,
		setting_decls: []
	};
	const slots = {
		used: 1,
		available: 2,
		slots: 3,
		max_slots: 5,
		next_price: 100,
		card_limit: 1024
	};
	const store = {
		decks: [deck],
		total: 1,
		status: "ready",
		failure: null,
		slots: null,
		slotsStatus: "idle",
		listDecks: vi.fn(async () => ({ ok: true, data: [deck] })),
		loadSlots: vi.fn(async () => ({ ok: true, data: slots })),
		loadBaseDecks: vi.fn(async () => ({ ok: true, data: [base] })),
		loadModCatalog: vi.fn(async () => ({
			ok: true,
			data: [{ id: "uni", folder: "uni", ok: true }]
		})),
		getDeck: vi.fn(async () => ({ ok: true, data: deck })),
		getDeckByCode: vi.fn(async () => ({ ok: true, data: deck })),
		deleteDeck: vi.fn(async () => ({ ok: true })),
		copyDeck: vi.fn(async () => ({ ok: true, data: deck })),
		copySharedDeck: vi.fn(async () => ({ ok: true, data: deck })),
		createDeck: vi.fn(async () => ({ ok: true, data: deck })),
		updateDeck: vi.fn(async () => ({ ok: true, data: deck }))
	};
	return { deck, store };
});

vi.mock("$stores/decksStore.svelte", () => ({
	storeDecks: fixtures.store,
	newDeckRequestId: () => "req-1"
}));

import DecksScreen from "$components/decks/DecksScreen.svelte";
import { storeNavigation } from "$stores/navigation.svelte";

async function openDeck(): Promise<void> {
	await fireEvent.click(screen.getByRole("button", { name: /Chaos Classic/ }));
	await screen.findByRole("button", { name: /Edit deck/ });
}

// jsdom dispatches popstate off a macrotask, and a single setTimeout(0) can
// still race it.
async function settle(): Promise<void> {
	await new Promise((resolve) => setTimeout(resolve, 0));
	await new Promise((resolve) => setTimeout(resolve, 0));
}

function browseShown(): boolean {
	return screen.queryByRole("button", { name: /Edit deck/ }) === null;
}

describe("DecksScreen back", () => {
	beforeEach(() => {
		window.localStorage.clear();
		window.history.replaceState(null, "", "/");
		storeNavigation.goto("main");
		storeNavigation.goto("decks");
	});

	afterEach(() => {
		cleanup();
		vi.restoreAllMocks();
	});

	it("closes the open deck on the back gesture and keeps the screen", async () => {
		render(DecksScreen);
		await openDeck();

		window.history.back();

		await waitFor(() => expect(browseShown()).toBe(true));
		expect(storeNavigation.current).toBe("decks");
		expect(screen.getByRole("tab", { name: /Own/ })).toBeInTheDocument();
	});

	it("returns to the deck from the editor on the back gesture", async () => {
		render(DecksScreen);
		await openDeck();

		await fireEvent.click(screen.getByRole("button", { name: /Edit deck/ }));
		await screen.findByRole("button", { name: /Back to deck/ });

		window.history.back();

		await screen.findByRole("button", { name: /Edit deck/ });
		expect(storeNavigation.current).toBe("decks");
	});

	it("shows the deck again when Back returns from another screen onto its entry", async () => {
		const first = render(DecksScreen);
		await openDeck();

		storeNavigation.goto("shop");
		first.unmount();
		window.history.back();
		await waitFor(() => expect(storeNavigation.current).toBe("decks"));

		render(DecksScreen);
		await screen.findByRole("button", { name: /Edit deck/ });

		window.history.back();

		await waitFor(() => expect(browseShown()).toBe(true));
		expect(storeNavigation.current).toBe("decks");
	});

	it("closes the deck on the back gesture while its share dialog is open", async () => {
		render(DecksScreen);
		await openDeck();

		await fireEvent.click(screen.getByRole("button", { name: /^Share$/ }));
		await screen.findByRole("dialog");

		window.history.back();

		await waitFor(() => expect(browseShown()).toBe(true));
		expect(screen.queryByRole("dialog")).not.toBeInTheDocument();
	});

	it("consumes the entry from the deck's own Back button", async () => {
		render(DecksScreen);
		await openDeck();

		await fireEvent.click(screen.getByRole("button", { name: /Back to decks/ }));
		await settle();
		expect(browseShown()).toBe(true);

		window.history.back();

		await waitFor(() => expect(storeNavigation.current).toBe("main"));
	});

	it("closes the deck from the Back button when no popstate arrives", async () => {
		vi.spyOn(window.history, "back").mockImplementation(() => {});
		vi.spyOn(window.history, "go").mockImplementation(() => {});
		render(DecksScreen);
		await openDeck();

		await fireEvent.click(screen.getByRole("button", { name: /Back to decks/ }));

		expect(browseShown()).toBe(true);
	});

	it("closes a deck opened from a shared link on the back gesture", async () => {
		const state = window.history.state;
		window.history.replaceState(state, "", "/decks?code=ABCDEFGH");
		render(DecksScreen);
		await screen.findByRole("button", { name: /Edit deck/ });

		window.history.back();

		await waitFor(() => expect(browseShown()).toBe(true));
		expect(storeNavigation.current).toBe("decks");
	});

	it("saves an edited deck with one entry, so Back lands on browse", async () => {
		render(DecksScreen);
		await openDeck();
		await fireEvent.click(screen.getByRole("button", { name: /Edit deck/ }));

		const save = await screen.findByRole("button", { name: /Save deck/ });
		await waitFor(() => expect(save).toBeEnabled());
		await fireEvent.click(save);
		await screen.findByRole("button", { name: /Edit deck/ });
		await settle();

		window.history.back();

		await waitFor(() => expect(browseShown()).toBe(true));
		expect(storeNavigation.current).toBe("decks");
	});

	it("saves a new deck with one entry, so Back lands on browse", async () => {
		render(DecksScreen);
		await fireEvent.click(screen.getByRole("button", { name: /New deck/ }));

		const name = await screen.findByRole("textbox", { name: /Deck name/ });
		await fireEvent.input(name, { target: { value: "Second deck" } });
		const save = screen.getByRole("button", { name: /Save deck/ });
		await waitFor(() => expect(save).toBeEnabled());
		await fireEvent.click(save);
		await screen.findByRole("button", { name: /Edit deck/ });
		await settle();

		window.history.back();

		await waitFor(() => expect(browseShown()).toBe(true));
		expect(storeNavigation.current).toBe("decks");
	});
});
