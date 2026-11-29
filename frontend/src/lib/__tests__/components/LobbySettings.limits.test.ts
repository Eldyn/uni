// The lobby settings panel's limits and lock: seat floor at the member count,
// the 16-seat ceiling, the 15-bot and 16-seat combined cap, one disabled state
// for every control once the match runs, and the non-host note.

import { describe, it, expect, vi, beforeEach } from "vitest";
import { render, screen } from "@testing-library/svelte";

const { updateSettings, rules, decks, auth, lobby } = vi.hoisted(() => ({
	updateSettings: vi.fn().mockResolvedValue({ ok: true }),
	rules: [] as Array<{ id: string; label: string; description: string }>,
	decks: [] as Array<{ id: string; name: string; namespace: string; mods: string[] }>,
	auth: { username: "eldyn", isLoggedIn: true },
	lobby: {
		current: null as unknown,
		updateSettings: vi.fn()
	}
}));

vi.mock("$stores/auth.svelte", () => ({ storeAuth: auth }));
vi.mock("$stores/catalog.svelte", () => ({ storeCatalog: { ensureLoaded: vi.fn(), rules } }));
vi.mock("$stores/deckCatalog.svelte", () => ({
	storeDeckCatalog: { fetchDecks: vi.fn(), decks }
}));
vi.mock("$stores/lobby.svelte", () => ({
	BotTakeoverMode: { PlayInstantly: 0, WaitUntilTurnEnd: 1 },
	storeLobby: lobby
}));

import LobbySettings from "$components/lobby/LobbySettings.svelte";

function members(count: number) {
	return Array.from({ length: count }, (_, index) => ({
		username: index === 0 ? "eldyn" : `player${index}`,
		is_connected: true,
		is_host: index === 0,
		is_bot: false,
		is_ready: false
	}));
}

function lobbyState(overrides: Record<string, unknown> = {}) {
	const { settings = {}, ...rest } = overrides as {
		settings?: Record<string, unknown>;
		[key: string]: unknown;
	};
	return {
		invite_code: "AAAAAA",
		host: "eldyn",
		name: "Lobby",
		status: "open",
		members: members(1),
		settings: {
			is_public: false,
			ranked: true,
			creative: false,
			scene: "",
			turn_time_limit_ms: 15000,
			allow_bot_replacement: false,
			allow_bot_takeover: false,
			max_players: 4,
			quit_deletes_match: false,
			bot_mode: 0,
			bot_count: 0,
			active_mods: [],
			mode: "standard",
			race_percent: 50,
			deck: { id: "classic", name: "Classic", namespace: "uni", mods: ["uni"] },
			...settings
		},
		...rest
	};
}

function seatSlider(): HTMLInputElement {
	return screen.getByLabelText("Max Players") as HTMLInputElement;
}

function botSlider(): HTMLInputElement {
	return screen.getByLabelText("Bot Count") as HTMLInputElement;
}

describe("LobbySettings limits", () => {
	beforeEach(() => {
		vi.clearAllMocks();
		auth.username = "eldyn";
		auth.isLoggedIn = true;
		lobby.current = lobbyState();
	});

	it("keeps the seat slider above the current member count", () => {
		lobby.current = lobbyState({ members: members(3), settings: { max_players: 16 } });

		render(LobbySettings);

		expect(seatSlider().min).toBe("3");
		expect(seatSlider().max).toBe("16");
	});

	it("caps the seat slider at sixteen seats", () => {
		lobby.current = lobbyState({ settings: { max_players: 4 } });

		render(LobbySettings);

		expect(seatSlider().min).toBe("2");
		expect(seatSlider().max).toBe("16");
	});

	it("caps bots at fifteen with one human seat", () => {
		lobby.current = lobbyState({ settings: { max_players: 16 } });

		render(LobbySettings);

		expect(botSlider().max).toBe("15");
	});

	it("never lets bots push the total past sixteen seats", () => {
		lobby.current = lobbyState({ members: members(3), settings: { max_players: 6 } });

		render(LobbySettings);

		expect(botSlider().max).toBe("3");
	});
});

describe("LobbySettings match lock and host note", () => {
	beforeEach(() => {
		vi.clearAllMocks();
		auth.username = "eldyn";
		auth.isLoggedIn = true;
		lobby.current = lobbyState();
	});

	it("disables every control with a visible reason while the match runs", () => {
		lobby.current = lobbyState({ status: "in-game" });

		render(LobbySettings);

		expect(screen.getByText(/Settings are locked while the match runs/)).toBeInTheDocument();
		expect(screen.getByRole("checkbox", { name: "Public Lobby" })).toBeDisabled();
		expect(seatSlider()).toBeDisabled();
		expect(botSlider()).toBeDisabled();
		expect(screen.getByRole("button", { name: /Play Instantly/ })).toBeDisabled();
		expect(screen.getByRole("button", { name: "Save as my deck" })).toBeDisabled();
	});

	it("tells a non-host viewer who owns the settings", () => {
		auth.username = "amico";

		render(LobbySettings);

		expect(screen.getByText("Only the host can change these settings.")).toBeInTheDocument();
		expect(screen.getByRole("checkbox", { name: "Public Lobby" })).toBeDisabled();
		expect(screen.getByRole("button", { name: /Play Instantly/ })).toBeDisabled();
	});
});
