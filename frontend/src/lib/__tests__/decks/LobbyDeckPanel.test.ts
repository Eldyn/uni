// The lobby deck panel: scope tabs, host-only selection, the member read-only
// view, the custom/saved state, the inline Apply payload and the save dialog.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor } from "@testing-library/svelte";
import LobbyDeckPanel from "$components/decks/LobbyDeckPanel.svelte";
import type { DeckBaseDeck, DeckRow } from "$stores/decksStore.svelte";

const lobby = vi.hoisted(() => ({
	current: null as unknown,
	selectDeck: vi.fn(),
	clearDeck: vi.fn(),
	applyDeck: vi.fn(),
	saveDeck: vi.fn(),
	updateSettings: vi.fn()
}));

const decks = vi.hoisted(() => ({
	decks: [] as DeckRow[],
	listDecks: vi.fn(),
	loadAllDecks: vi.fn(),
	loadBaseDecks: vi.fn(),
	loadModCatalog: vi.fn(),
	loadSlots: vi.fn()
}));

const auth = vi.hoisted(() => ({ username: "eldyn", isLoggedIn: true }));

vi.mock("$stores/lobby.svelte", () => ({ storeLobby: lobby }));
vi.mock("$stores/decksStore.svelte", () => ({ storeDecks: decks }));
vi.mock("$stores/auth.svelte", () => ({ storeAuth: auth }));

function deckRow(overrides: Partial<DeckRow> = {}): DeckRow {
	return {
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
		updated_s: 1_760_000_100,
		...overrides
	};
}

const OWN = deckRow();
const FRIEND = deckRow({
	deck_id: 8,
	name: "Friend deck",
	owned: false,
	owner: "amico",
	visibility: "friends"
});
const PUBLIC = deckRow({
	deck_id: 9,
	name: "Public deck",
	owned: false,
	owner: "rival",
	visibility: "public",
	availability: { ok: false, missing_mods: ["seven_zero"] }
});

const BASE: DeckBaseDeck = {
	id: "classic",
	name: "Classic",
	namespace: "uni",
	mods: ["uni"],
	cards: { "uni:red": 20, "uni:blue": 5 },
	settings: { "uni:starting_cards": 7 },
	valid: true,
	setting_decls: [
		{
			key: "uni:starting_cards",
			mod: "uni",
			label: "Starting cards",
			unit: "",
			step: 1,
			default: 7,
			min: 5,
			max: 20
		}
	]
};

function lobbyState(
	settings: Record<string, unknown> = {
		active_mods: ["uni", "seven_zero"],
		saved_deck_uid: 7,
		deck: {
			id: "classic",
			name: "Classic",
			namespace: "uni",
			mods: ["uni", "seven_zero"],
			cards: { "uni:red": 4, "uni:blue": 5 },
			settings: { "uni:starting_cards": 9 }
		}
	}
) {
	return {
		invite_code: "AAAAAA",
		host: "eldyn",
		name: "Lobby",
		members: [],
		settings: {
			is_public: true,
			ranked: true,
			active_mods: [],
			turn_time_limit_ms: 15_000,
			quit_deletes_match: false,
			max_players: 4,
			bot_count: 0,
			bot_mode: 0,
			allow_bot_takeover: false,
			allow_bot_replacement: false,
			mode: "standard",
			...settings
		}
	};
}

function ok<T>(data: T) {
	return Promise.resolve({ ok: true as const, data });
}

describe("LobbyDeckPanel", () => {
	beforeEach(() => {
		vi.clearAllMocks();
		auth.username = "eldyn";
		auth.isLoggedIn = true;
		lobby.current = lobbyState();
		lobby.selectDeck.mockResolvedValue({ ok: true });
		lobby.clearDeck.mockResolvedValue({ ok: true });
		lobby.applyDeck.mockResolvedValue({ ok: true });
		lobby.saveDeck.mockResolvedValue({ ok: true });
		decks.decks = [];
		decks.loadAllDecks.mockReturnValue(ok([OWN, FRIEND, PUBLIC]));
		decks.loadBaseDecks.mockReturnValue(ok([BASE]));
		decks.loadModCatalog.mockReturnValue(
			ok([
				{ id: "uni", folder: "uni", ok: true },
				{ id: "seven_zero", folder: "seven_zero", ok: true }
			])
		);
		decks.loadSlots.mockReturnValue(
			ok({ used: 1, available: 2, slots: 3, max_slots: 5, next_price: 100, card_limit: 1024 })
		);
	});

	it("lists the own decks with owner, base and availability", async () => {
		render(LobbyDeckPanel);

		await waitFor(() => expect(screen.getByText("Own deck")).toBeInTheDocument());
		expect(screen.getByText("by eldyn · Base: uni:classic")).toBeInTheDocument();
		expect(screen.getByText("Playable")).toBeInTheDocument();
		expect(screen.getByText("Saved deck: Classic")).toBeInTheDocument();
	});

	it("loads its own list and leaves the Browse page state alone", async () => {
		render(LobbyDeckPanel);

		await waitFor(() => expect(screen.getByText("Own deck")).toBeInTheDocument());
		expect(decks.loadAllDecks).toHaveBeenCalledTimes(1);
		expect(decks.listDecks).not.toHaveBeenCalled();
		expect(decks.decks).toEqual([]);
	});

	it("switches to the friends and public scopes", async () => {
		render(LobbyDeckPanel);

		await fireEvent.click(screen.getByRole("tab", { name: /Friends/ }));

		expect(screen.getByText("Friend deck")).toBeInTheDocument();
		expect(screen.queryByText("Own deck")).not.toBeInTheDocument();

		await fireEvent.click(screen.getByRole("tab", { name: /Public/ }));

		expect(screen.getByText("Public deck")).toBeInTheDocument();
		expect(screen.getByText("Missing 1")).toBeInTheDocument();
	});

	it("sends lobby_select_deck and never writes the settings locally", async () => {
		render(LobbyDeckPanel);
		await screen.findByText("Own deck");

		await fireEvent.click(screen.getByRole("button", { name: /Own deck/ }));

		await waitFor(() => expect(lobby.selectDeck).toHaveBeenCalledWith(7));
		expect(lobby.updateSettings).not.toHaveBeenCalled();
	});

	it("shows a read-only picker to a member", async () => {
		auth.username = "amico";
		render(LobbyDeckPanel);
		await screen.findByText("Own deck");

		expect(screen.getByText(/The host chooses the deck\./)).toBeInTheDocument();
		expect(screen.getByRole("button", { name: /Own deck/ })).toBeDisabled();
		expect(screen.queryByRole("button", { name: "Edit deck inline" })).not.toBeInTheDocument();
	});

	it("marks a custom configuration", async () => {
		lobby.current = lobbyState({
			active_mods: ["uni"],
			saved_deck_uid: null,
			deck: {}
		});
		render(LobbyDeckPanel);

		expect(screen.getAllByText("Custom deck").length).toBeGreaterThan(0);
		expect(screen.getByRole("button", { name: "Custom" })).toHaveAttribute("aria-pressed", "true");
	});

	it("applies the inline form as a reference plus overrides", async () => {
		render(LobbyDeckPanel);
		await screen.findByText("Own deck");

		await fireEvent.click(screen.getByRole("button", { name: "Edit deck inline" }));
		await screen.findByRole("heading", { name: "Edit the lobby deck" });

		expect(screen.queryByLabelText("Deck name")).not.toBeInTheDocument();
		expect(screen.getByText("9 / 1024 cards")).toBeInTheDocument();

		await fireEvent.click(screen.getByRole("button", { name: "Apply" }));

		await waitFor(() => expect(lobby.applyDeck).toHaveBeenCalledTimes(1));
		expect(lobby.applyDeck).toHaveBeenCalledWith({
			base_deck: "uni:classic",
			mods: ["seven_zero", "uni"],
			overrides: {
				cards: { "uni:red": 4 },
				settings: { "uni:starting_cards": 9 }
			}
		});
	});

	it("saves the lobby configuration with a name and description", async () => {
		render(LobbyDeckPanel);

		await fireEvent.click(screen.getByRole("button", { name: "Save as my deck" }));
		await fireEvent.input(screen.getByLabelText("Deck name"), {
			target: { value: "Chaos" }
		});
		await fireEvent.input(screen.getByLabelText("Description"), {
			target: { value: "From the lobby." }
		});
		await fireEvent.click(screen.getByRole("button", { name: "Save deck" }));

		await waitFor(() => expect(lobby.saveDeck).toHaveBeenCalledWith("Chaos", "From the lobby."));
		expect(await screen.findByText(/Saved “Chaos” to your decks\./)).toBeInTheDocument();
	});

	it("lists the missing ids of a refused save", async () => {
		lobby.saveDeck.mockResolvedValue({
			ok: false,
			code: "rule_not_owned",
			detail: "seven_zero, draw_stacking"
		});
		render(LobbyDeckPanel);

		await fireEvent.click(screen.getByRole("button", { name: "Save as my deck" }));
		await fireEvent.input(screen.getByLabelText("Deck name"), {
			target: { value: "Needs mods" }
		});
		await fireEvent.click(screen.getByRole("button", { name: "Save deck" }));

		await waitFor(() =>
			expect(
				screen.getByText("You do not own every mod this lobby needs. These are missing:")
			).toBeInTheDocument()
		);
		expect(screen.getByText("seven_zero")).toBeInTheDocument();
		expect(screen.getByText("draw_stacking")).toBeInTheDocument();
		expect(screen.getAllByText("needs this mod")).toHaveLength(2);
	});
});
