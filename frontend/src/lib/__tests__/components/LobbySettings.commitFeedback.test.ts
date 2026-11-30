// Result-aware commits in the lobby panel, the hand size living in the Deck
// section, and the non-host matrix staying fully disabled.

import { describe, it, expect, vi, beforeEach } from "vitest";
import { render, screen, fireEvent, waitFor } from "@testing-library/svelte";

const { rules, decks, auth, lobby } = vi.hoisted(() => ({
	rules: [] as Array<{ id: string; label: string; description: string }>,
	decks: [
		{
			id: "classic",
			name: "Classic",
			namespace: "uni",
			mods: ["uni"],
			setting_decls: [
				{
					key: "uni:starting_cards",
					mod: "uni",
					label: "Starting hand",
					unit: "",
					step: 1,
					default: 7,
					min: 2,
					max: 20
				}
			]
		}
	] as unknown[],
	auth: { username: "eldyn", isLoggedIn: true },
	lobby: { current: null as any, updateSettings: vi.fn() }
}));

vi.mock("$stores/auth.svelte", () => ({ storeAuth: auth }));
vi.mock("$stores/catalog.svelte", () => ({ storeCatalog: { ensureLoaded: vi.fn(), rules } }));
vi.mock("$stores/deckCatalog.svelte", () => ({
	storeDeckCatalog: { fetchDecks: vi.fn(), decks, isLoading: false, error: false }
}));
vi.mock("$stores/lobby.svelte", () => ({
	BotTakeoverMode: { PlayInstantly: 0, WaitUntilTurnEnd: 1 },
	storeLobby: lobby
}));

import LobbySettings from "$components/lobby/LobbySettings.svelte";

function lobbyState(host = "eldyn") {
	return {
		invite_code: "AAAAAA",
		host,
		name: "Lobby",
		status: "open",
		members: [{ username: "eldyn", is_connected: true, is_host: true, is_bot: false }],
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
			bot_mode: 1,
			bot_count: 0,
			active_mods: [],
			mode: "standard",
			race_percent: 50,
			deck: { id: "classic", name: "Classic", namespace: "uni", mods: ["uni"], settings: {} }
		}
	};
}

function timer(): HTMLInputElement {
	return screen.getByLabelText("Turn Timer") as HTMLInputElement;
}

describe("LobbySettings result-aware commits", () => {
	beforeEach(() => {
		vi.clearAllMocks();
		auth.username = "eldyn";
		lobby.current = lobbyState();
	});

	it("resyncs the control and shows a localised message after a refusal", async () => {
		lobby.updateSettings.mockResolvedValue({ ok: false, code: "match_already_started" });
		render(LobbySettings);
		await fireEvent.click(screen.getByRole("button", { name: "Turn Timer +" }));
		expect(await screen.findByText("The match has already started.")).toBeInTheDocument();
		await waitFor(() => expect(timer().value).toBe("15"));
	});

	it("resyncs the control when the server clamped the value", async () => {
		lobby.updateSettings.mockResolvedValue({ ok: true });
		render(LobbySettings);
		await fireEvent.click(screen.getByRole("button", { name: "Turn Timer +" }));
		expect(await screen.findByText(/adjusted/i)).toBeInTheDocument();
		await waitFor(() => expect(timer().value).toBe("15"));
	});

	it("shows nothing extra when the commit is accepted unchanged", async () => {
		lobby.updateSettings.mockImplementation(async (patch: Record<string, number>) => {
			lobby.current.settings.turn_time_limit_ms = patch.turn_time_limit_ms;
			return { ok: true };
		});
		render(LobbySettings);
		await fireEvent.click(screen.getByRole("button", { name: "Turn Timer +" }));
		await new Promise((resolve) => setTimeout(resolve, 20));
		expect(screen.queryByText(/adjusted/i)).toBeNull();
	});
});

describe("LobbySettings layout and host hygiene", () => {
	beforeEach(() => {
		vi.clearAllMocks();
		auth.username = "eldyn";
		lobby.current = lobbyState();
	});

	it("places the hand size in the Deck section, not under Game Rules", () => {
		const { container } = render(LobbySettings);
		const sections = Array.from(container.querySelectorAll("section.settings-section"));
		const holder = sections.find((section) =>
			section.querySelector("#deck-setting-uni-starting-cards")
		);
		expect(holder?.textContent).toContain("Deck");
		expect(holder?.textContent).not.toContain("Game Rules");
	});

	it("shows one host note and disables every control for a non-host", () => {
		auth.username = "bob";
		const { container } = render(LobbySettings);
		expect(screen.getAllByText("Only the host can change these settings.")).toHaveLength(1);
		const controls = container.querySelectorAll(
			"input[type=range], input[type=checkbox], button.slider-nudge"
		);
		expect(controls.length).toBeGreaterThan(0);
		for (const control of controls) expect((control as HTMLInputElement).disabled).toBe(true);
		expect(
			container.querySelector(".bot-mode [aria-disabled='true'], .bot-mode [disabled]")
		).not.toBeNull();
	});

	it("shows the localised rules header once", () => {
		render(LobbySettings);
		expect(screen.getAllByText("Custom Rules")).toHaveLength(1);
	});
});
