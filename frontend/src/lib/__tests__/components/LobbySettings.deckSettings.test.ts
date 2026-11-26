import { describe, it, expect, vi, beforeEach } from "vitest";
import { render, screen } from "@testing-library/svelte";
import { flushSync } from "svelte";

const { updateSettings, rules, auth, lobby } = vi.hoisted(() => ({
	updateSettings: vi.fn().mockResolvedValue({ ok: true }),
	rules: [] as Array<{ id: string; label: string; description: string }>,
	auth: { username: "eldyn" },
	lobby: {
		host: "eldyn",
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
			deck: {
				id: "classic",
				name: "Classic",
				namespace: "uni",
				mods: ["uni"],
				cards: { "uni:wild": 4 },
				settings: { "uni:starting_cards": 9 }
			} as unknown
		}
	}
}));

vi.mock("$stores/auth.svelte", () => ({ storeAuth: auth }));
vi.mock("$stores/catalog.svelte", () => ({ storeCatalog: { ensureLoaded: vi.fn(), rules } }));
vi.mock("$stores/lobby.svelte", () => ({
	BotTakeoverMode: { PlayInstantly: 0, WaitUntilTurnEnd: 1 },
	storeLobby: { current: lobby, updateSettings }
}));
vi.mock("$stores/modTexts.svelte", () => ({
	storeModTexts: {
		revision: 0,
		resolve: (key: string) =>
			key === "uni:setting.starting_cards.label" ? "Starting Hand Size" : null
	}
}));

import { storeDeckCatalog } from "$stores/deckCatalog.svelte";
import LobbySettings from "$components/lobby/LobbySettings.svelte";

const DECL = {
	key: "uni:starting_cards",
	mod: "uni",
	label: "uni:setting.starting_cards.label",
	unit: "uni:setting.starting_cards.unit",
	step: 1,
	default: 7,
	min: 2,
	max: 20
};

const CLASSIC = {
	id: "classic",
	name: "Classic",
	namespace: "uni",
	mods: ["uni"],
	setting_decls: [{ ...DECL }]
};

function selectedDeck(id: string, namespace: string, settings: Record<string, number> = {}) {
	return {
		id,
		name: id,
		namespace,
		mods: [namespace],
		cards: { [`${namespace}:wild`]: 4 },
		settings
	};
}

describe("LobbySettings deck settings", () => {
	beforeEach(() => {
		vi.clearAllMocks();
		vi.spyOn(storeDeckCatalog, "fetchDecks").mockResolvedValue(undefined);
		storeDeckCatalog.decks = [{ ...CLASSIC, setting_decls: [{ ...DECL }] }];
		auth.username = "eldyn";
		rules.length = 0;
		lobby.host = "eldyn";
		lobby.settings.deck = selectedDeck("classic", "uni", { "uni:starting_cards": 9 });
	});

	it("shows the mod-declared starting-hand slider to a host with a uni deck", () => {
		const { container } = render(LobbySettings);
		const slider = container.querySelector("#deck-setting-uni-starting-cards");
		expect(slider).not.toBeNull();
		expect(slider?.getAttribute("type")).toBe("range");
		expect((slider as HTMLInputElement).value).toBe("9");
	});

	it("keeps every declaration key separator in the slider id", () => {
		const { container } = render(LobbySettings);
		const sliders = Array.from(container.querySelectorAll("input[type=range]"));
		expect(sliders.map((slider) => slider.id)).toContain("deck-setting-uni-starting-cards");
		expect(sliders.map((slider) => slider.id)).not.toContain("deck-setting-uni-starting_cards");
	});

	it("hides the slider when no catalogue declaration is available", () => {
		storeDeckCatalog.decks = [{ ...CLASSIC, setting_decls: [] }];
		const { container } = render(LobbySettings);
		expect(container.querySelector("#deck-setting-uni-starting-cards")).toBeNull();
	});

	it("asks for a deck instead of offering unused settings", () => {
		lobby.settings.deck = {};
		const { container } = render(LobbySettings);
		expect(container.querySelector("#deck-setting-uni-starting-cards")).toBeNull();
		expect(screen.getByText("Pick a deck to edit its settings.")).toBeTruthy();
		expect(updateSettings).not.toHaveBeenCalled();
	});

	it("does not show the starting-hand slider for a selected non-uni deck", () => {
		storeDeckCatalog.decks = [
			{ ...CLASSIC, setting_decls: [{ ...DECL }] },
			{ id: "party", name: "Party", namespace: "party", mods: ["party"], setting_decls: [] }
		];
		lobby.settings.deck = selectedDeck("party", "party");
		const { container } = render(LobbySettings);
		expect(container.querySelector("#deck-setting-uni-starting-cards")).toBeNull();
	});

	it("recovers the slider when the catalogue loads after the deck selection", () => {
		storeDeckCatalog.decks = [];
		const { container } = render(LobbySettings);
		expect(container.querySelector("#deck-setting-uni-starting-cards")).toBeNull();
		storeDeckCatalog.decks = [{ ...CLASSIC, setting_decls: [{ ...DECL }] }];
		flushSync();
		expect(container.querySelector("#deck-setting-uni-starting-cards")).not.toBeNull();
	});
});
