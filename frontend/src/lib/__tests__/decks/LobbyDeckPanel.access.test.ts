// The lobby deck panel's access rules: a real signed-out state that issues no
// deck request, no freestyle control, the match lock, and one message per
// refusal code.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor } from "@testing-library/svelte";
import LobbyDeckPanel from "$components/decks/LobbyDeckPanel.svelte";
import type { DeckRow } from "$stores/decksStore.svelte";

const lobby = vi.hoisted(() => ({
	current: null as unknown,
	selectDeck: vi.fn(),
	applyDeck: vi.fn(),
	saveDeck: vi.fn(),
	updateSettings: vi.fn()
}));

const decks = vi.hoisted(() => ({
	decks: [] as DeckRow[],
	loadAllDecks: vi.fn(),
	loadBaseDecks: vi.fn(),
	loadModCatalog: vi.fn(),
	loadSlots: vi.fn()
}));

const auth = vi.hoisted(() => ({ username: "eldyn", isLoggedIn: true }));
const nav = vi.hoisted(() => ({ gotoAuth: vi.fn() }));

vi.mock("$stores/lobby.svelte", () => ({ storeLobby: lobby }));
vi.mock("$stores/decksStore.svelte", () => ({ storeDecks: decks }));
vi.mock("$stores/auth.svelte", () => ({ storeAuth: auth }));
vi.mock("$stores/navigation.svelte", () => ({ storeNavigation: nav }));

const OWN = {
	deck_id: 7,
	name: "Own deck",
	description: "A deck.",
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
} as unknown as DeckRow;

function lobbyState(status: "open" | "in-game" = "open") {
	return {
		invite_code: "AAAAAA",
		host: "eldyn",
		name: "Lobby",
		status,
		members: [],
		settings: {
			is_public: true,
			ranked: true,
			active_mods: [],
			saved_deck_uid: 7,
			turn_time_limit_ms: 15_000,
			quit_deletes_match: false,
			max_players: 4,
			bot_count: 0,
			bot_mode: 0,
			allow_bot_takeover: false,
			allow_bot_replacement: false,
			mode: "standard",
			deck: { id: "classic", name: "Classic", namespace: "uni", mods: ["uni"] }
		}
	};
}

describe("LobbyDeckPanel access", () => {
	beforeEach(() => {
		vi.clearAllMocks();
		auth.username = "eldyn";
		auth.isLoggedIn = true;
		lobby.current = lobbyState();
		lobby.selectDeck.mockResolvedValue({ ok: true });
		lobby.applyDeck.mockResolvedValue({ ok: true });
		lobby.saveDeck.mockResolvedValue({ ok: true });
		decks.loadAllDecks.mockResolvedValue({ ok: true, data: [OWN] });
		decks.loadBaseDecks.mockResolvedValue({ ok: true, data: [] });
		decks.loadModCatalog.mockResolvedValue({ ok: true, data: [] });
		decks.loadSlots.mockResolvedValue({ ok: true, data: null });
	});

	it("shows a signed-out state instead of a permanent loading line", async () => {
		auth.isLoggedIn = false;
		auth.username = "";

		render(LobbyDeckPanel);

		expect(screen.getByText("Sign in to choose a deck")).toBeInTheDocument();
		expect(screen.getByText(/need an account/)).toBeInTheDocument();
		expect(screen.queryByText(/Loading/)).toBeNull();
		expect(screen.queryByRole("tab")).toBeNull();
		await waitFor(() => expect(decks.loadAllDecks).not.toHaveBeenCalled());
	});

	it("sends a signed-out viewer to the sign-in form", async () => {
		auth.isLoggedIn = false;
		auth.username = "";

		render(LobbyDeckPanel);
		await fireEvent.click(screen.getByRole("button", { name: "Sign in" }));

		expect(nav.gotoAuth).toHaveBeenCalledWith("login");
	});

	it("has no freestyle control left", async () => {
		render(LobbyDeckPanel);
		await screen.findByText("Own deck");

		expect(screen.queryByRole("button", { name: "Custom" })).toBeNull();
		expect(screen.queryByText(/not one of your saved decks/)).toBeNull();
	});

	it("locks every deck control while the match runs", async () => {
		lobby.current = lobbyState("in-game");
		render(LobbyDeckPanel);
		await screen.findByText("Own deck");

		expect(screen.getByText(/Deck changes are locked/)).toBeInTheDocument();
		expect(screen.getByRole("button", { name: /Own deck/ })).toBeDisabled();
		expect(screen.getByRole("button", { name: "Save as my deck" })).toBeDisabled();
		expect(screen.getByRole("button", { name: "Edit deck inline" })).toBeDisabled();
	});

	it("maps a signed-out refusal to its own message", async () => {
		lobby.selectDeck.mockResolvedValue({ ok: false, code: "sign_in_required" });
		render(LobbyDeckPanel);
		await fireEvent.click(await screen.findByRole("button", { name: /Own deck/ }));

		expect(await screen.findByText("Sign in to change the deck.")).toBeInTheDocument();
	});

	it("maps the match lock refusal to its own message", async () => {
		lobby.selectDeck.mockResolvedValue({ ok: false, code: "match_already_started" });
		render(LobbyDeckPanel);
		await fireEvent.click(await screen.findByRole("button", { name: /Own deck/ }));

		expect(
			await screen.findByText("Settings are locked while the match runs.")
		).toBeInTheDocument();
	});
});
