// The deck editor resolves setting labels and units through the mod texts,
// exactly like the lobby form, and falls back to the literal text.

import { describe, it, expect, vi, beforeEach } from "vitest";
import { render, screen } from "@testing-library/svelte";
import DeckEditor from "$components/decks/DeckEditor.svelte";

const store = vi.hoisted(() => ({
	getDeck: vi.fn(),
	loadBaseDecks: vi.fn(),
	loadModCatalog: vi.fn(),
	loadSlots: vi.fn(),
	createDeck: vi.fn(),
	updateDeck: vi.fn()
}));

vi.mock("$stores/decksStore.svelte", () => ({ storeDecks: store }));
vi.mock("$stores/modTexts.svelte", () => ({
	storeModTexts: {
		revision: 0,
		resolve: (key: string, params: Record<string, number>) =>
			key === "uni:setting.label"
				? "Starting hand"
				: key === "uni:setting.unit"
					? `${params.count} cards`
					: null
	}
}));

const BASE = {
	id: "classic",
	name: "Classic",
	namespace: "uni",
	mods: ["uni"],
	cards: { "uni:red": 20 },
	settings: { "uni:starting_cards": 7 },
	valid: true,
	setting_decls: [
		{
			key: "uni:starting_cards",
			mod: "uni",
			label: "uni:setting.label",
			unit: "uni:setting.unit",
			step: 1,
			default: 7,
			min: 5,
			max: 20
		}
	]
};

function ok<T>(data: T) {
	return Promise.resolve({ ok: true as const, data });
}

describe("DeckEditor setting text keys", () => {
	beforeEach(() => {
		vi.resetAllMocks();
		store.loadBaseDecks.mockReturnValue(ok([BASE]));
		store.loadModCatalog.mockReturnValue(ok([{ id: "uni", folder: "uni", ok: true }]));
		store.loadSlots.mockReturnValue(
			ok({ used: 0, available: 3, slots: 3, max_slots: 5, next_price: 100, card_limit: 1024 })
		);
	});

	it("resolves the label and unit of a setting", async () => {
		render(DeckEditor, { deckId: null, onback: () => {}, onsaved: () => {} });
		await screen.findByRole("heading", { name: "New deck" });
		expect(await screen.findByText("Starting hand")).toBeInTheDocument();
		expect(screen.getByText("7 cards")).toBeInTheDocument();
		expect(screen.queryByText("uni:setting.label")).toBeNull();
	});
});
