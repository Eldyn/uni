import { describe, it, expect, vi, beforeEach } from "vitest";
import { render, screen, fireEvent, waitFor } from "@testing-library/svelte";

const { updateSettings, rules, decks, auth } = vi.hoisted(() => ({
	updateSettings: vi.fn().mockResolvedValue({ ok: true }),
	rules: [] as Array<{
		id: string;
		label: string;
		description: string;
		owned?: boolean;
		item?: string | null;
	}>,
	decks: [] as Array<{ id: string; name: string; namespace: string; mods: string[] }>,
	auth: { username: "eldyn" }
}));

vi.mock("$stores/auth.svelte", () => ({ storeAuth: auth }));
vi.mock("$stores/catalog.svelte", () => ({
	storeCatalog: { ensureLoaded: vi.fn(), rules }
}));
vi.mock("$stores/deckCatalog.svelte", () => ({
	storeDeckCatalog: { fetchDecks: vi.fn(), decks }
}));
vi.mock("$stores/lobby.svelte", () => ({
	BotTakeoverMode: { PlayInstantly: 0, WaitUntilTurnEnd: 1 },
	storeLobby: {
		current: {
			host: "eldyn",
			settings: {
				is_public: true,
				ranked: true,
				creative: false,
				scene: "",
				turn_time_limit_ms: 15000,
				allow_bot_replacement: false,
				allow_bot_takeover: false,
				starting_cards: 7,
				max_players: 4,
				quit_deletes_match: false,
				bot_mode: 0,
				bot_count: 1,
				active_mods: [],
				mode: "standard",
				race_percent: 50
			}
		},
		updateSettings
	}
}));

import { storeLobby } from "$stores/lobby.svelte";
import { setRuleCatalogueForTest } from "$lib/shop/rules";
import LobbySettings from "$components/lobby/LobbySettings.svelte";

const PARTY_RULE = {
	id: "progressive",
	label: "Progressive",
	description: "Escalating draw penalties.",
	item: "uni:rules_party"
};

describe("LobbySettings rule ownership", () => {
	beforeEach(() => {
		vi.clearAllMocks();
		auth.username = "eldyn";
		decks.length = 0;
		rules.length = 0;
		(storeLobby as any).current.settings.active_mods = [];
		setRuleCatalogueForTest({
			official: [],
			items: [
				{
					id: "uni:rules_party",
					name: "Party Rules",
					mods: ["progressive"],
					requires_mods: [],
					rarity: "rare",
					price: 250,
					starter: false,
					hidden: false,
					order: 10
				}
			]
		});
	});

	it("locks an unowned rule and names the shop item", () => {
		rules.push({ ...PARTY_RULE, owned: false });
		render(LobbySettings);

		expect(screen.getByRole("checkbox", { name: "Progressive" })).toBeDisabled();
		expect(screen.getByText("Not owned. Get Party Rules in the shop.")).toBeInTheDocument();
	});

	it("keeps an owned rule enabled", () => {
		rules.push({ ...PARTY_RULE, owned: true });
		render(LobbySettings);

		expect(screen.getByRole("checkbox", { name: "Progressive" })).toBeEnabled();
		expect(screen.queryByText(/Not owned\./)).toBeNull();
	});

	it("keeps an enabled rule unlocked even when it reads as unowned", () => {
		rules.push({ ...PARTY_RULE, owned: false });
		(storeLobby as any).current.settings.active_mods = ["progressive"];
		render(LobbySettings);

		expect(screen.getByRole("checkbox", { name: "Progressive" })).toBeEnabled();
		expect(screen.queryByText(/Not owned\./)).toBeNull();
	});

	it("resyncs the checkbox and shows the hint after rule_not_owned", async () => {
		rules.push({ ...PARTY_RULE, owned: true });
		updateSettings.mockResolvedValueOnce({
			ok: false,
			code: "rule_not_owned",
			detail: "progressive"
		});
		render(LobbySettings);

		const checkbox = screen.getByRole("checkbox", { name: "Progressive" });
		await fireEvent.click(checkbox);

		expect(updateSettings).toHaveBeenCalledWith({ active_mods: ["progressive"] });
		await waitFor(() =>
			expect(screen.getByRole("checkbox", { name: "Progressive" })).not.toBeChecked()
		);
		expect(screen.getByText("Not owned. Get Party Rules in the shop.")).toBeInTheDocument();
	});
});
