import { describe, it, expect, vi, beforeEach } from "vitest";
import { render, screen } from "@testing-library/svelte";
import { flushSync } from "svelte";
import DeckSettingsForm from "$components/lobby/settings/DeckSettingsForm.svelte";
import { storeDeckCatalog } from "$stores/deckCatalog.svelte";
import { storeLobby } from "$stores/lobby.svelte";

vi.mock("$stores/modTexts.svelte", () => ({
	storeModTexts: {
		revision: 0,
		resolve: (key: string, params: Record<string, number>) =>
			key === "uni:starting_cards.label"
				? "Starting hand"
				: key === "uni:starting_cards.unit"
					? `${params.count} cards`
					: null
	}
}));

function seedLobby(deck: Record<string, unknown> | undefined, maxPlayers?: number) {
	(storeLobby as unknown as { current: unknown }).current = {
		host: "alice",
		settings: { deck, ...(maxPlayers === undefined ? {} : { max_players: maxPlayers }) }
	};
}

describe("DeckSettingsForm", () => {
	beforeEach(() => {
		storeDeckCatalog.decks = [
			{
				id: "uni:classic",
				name: "Classic",
				namespace: "uni",
				mods: ["uni"],
				setting_decls: [
					{
						key: "uni:starting_cards",
						mod: "uni",
						label: "uni:starting_cards.label",
						unit: "uni:starting_cards.unit",
						step: 1,
						default: 7,
						min: 2,
						max: 20
					}
				]
			}
		];
	});

	it("builds one slider per declared lobby setting, labelled from the mod texts", () => {
		seedLobby({ id: "uni:classic", namespace: "uni", settings: { "uni:starting_cards": 9 } });
		render(DeckSettingsForm, { disabled: false });
		flushSync();
		expect(screen.getByText("Starting hand")).toBeTruthy();
		expect(screen.getByText("9 cards")).toBeTruthy();
	});

	it("renders nothing when the deck declares no lobby setting", () => {
		storeDeckCatalog.decks = [
			{ id: "uni:classic", name: "Classic", namespace: "uni", mods: ["uni"], setting_decls: [] }
		];
		seedLobby({ id: "uni:classic", namespace: "uni", settings: {} });
		const { container } = render(DeckSettingsForm, { disabled: false });
		flushSync();
		expect(container.querySelectorAll("input[type=range]").length).toBe(0);
	});

	it("caps the hand-size slider below a deal that consumes the whole deck", () => {
		seedLobby({
			id: "uni:classic",
			namespace: "uni",
			settings: { "uni:starting_cards": 3 },
			cards: { "uni:red_0": 48 },
			deal: { hand_size: "@settings.uni:starting_cards" }
		});
		render(DeckSettingsForm, { disabled: false });
		flushSync();
		const slider = screen.getByRole("slider") as HTMLInputElement;
		expect(slider.max).toBe("2");
		expect(screen.getByText("2 cards")).toBeTruthy();
	});

	it("uses the lobby seat count, not the contract ceiling, for the cap", () => {
		seedLobby(
			{
				id: "uni:classic",
				namespace: "uni",
				settings: { "uni:starting_cards": 7 },
				cards: { "uni:red_0": 108 },
				deal: { hand_size: "@settings.uni:starting_cards" }
			},
			4
		);
		render(DeckSettingsForm, { disabled: false });
		flushSync();
		const slider = screen.getByRole("slider") as HTMLInputElement;
		expect(slider.max).toBe("20");
	});

	it("keeps the slider max at the declared minimum for a small deck", () => {
		seedLobby(
			{
				id: "uni:classic",
				namespace: "uni",
				settings: { "uni:starting_cards": 2 },
				cards: { "uni:red_0": 30 },
				deal: { hand_size: "@settings.uni:starting_cards" }
			},
			16
		);
		render(DeckSettingsForm, { disabled: false });
		flushSync();
		const slider = screen.getByRole("slider") as HTMLInputElement;
		expect(slider.max).toBe("2");
	});

	it("falls back to the manifest default when the bag has no value", () => {
		seedLobby({ id: "uni:classic", namespace: "uni", settings: {} });
		render(DeckSettingsForm, { disabled: true });
		flushSync();
		expect(screen.getByText("7 cards")).toBeTruthy();
	});
});
