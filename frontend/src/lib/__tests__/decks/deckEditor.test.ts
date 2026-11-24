// The deck editor helpers: base seeding, the exact payload, changed-only
// overrides, the resolved card total, missing mods and form validation.

import { describe, expect, it } from "vitest";
import {
	baseDeckCardKinds,
	baseDeckKey,
	baseDeckSettingDecls,
	baseDeckSettings,
	buildDeckPayload,
	DECK_DESCRIPTION_LIMIT,
	DECK_NAME_LIMIT,
	findBaseDeck,
	missingMods,
	modChoices,
	resolvedCardTotal,
	seedDeckDraft,
	totalCards,
	validateDeckDraft,
	type DeckDraft
} from "$lib/decks/deckEditor";
import type { DeckBaseDeck, DeckModRow, DeckRow } from "$stores/decksStore.svelte";

const BASE: DeckBaseDeck = {
	id: "classic",
	name: "Classic",
	namespace: "uni",
	mods: ["uni"],
	cards: { "uni:red": 20, "uni:blue": 20 },
	settings: { "uni:starting_cards": 7 },
	valid: true,
	setting_decls: [
		{
			key: "uni:starting_cards",
			mod: "uni",
			label: "Starting cards",
			unit: "cards",
			step: 1,
			default: 7,
			min: 5,
			max: 20
		}
	]
};

const OTHER: DeckBaseDeck = {
	...BASE,
	id: "small",
	name: "Small",
	cards: { "uni:red": 10 },
	settings: { "uni:starting_cards": 5 },
	mods: ["uni", "small_rules"]
};

const STORED: DeckRow = {
	deck_id: 7,
	name: "Chaos Classic",
	description: "Seven-zero stack.",
	visibility: "public",
	base_deck: "uni:classic",
	mods: ["uni", "seven_zero"],
	overrides: { cards: { "uni:red": 4 }, settings: { "uni:starting_cards": 9 } },
	copy_of: null,
	shared: false,
	owned: true,
	owner: "eldyn",
	availability: { ok: true, missing_mods: [] },
	created_s: 1,
	updated_s: 2
};

const CATALOG: DeckModRow[] = [
	{ id: "uni", folder: "uni", ok: true },
	{ id: "seven_zero", folder: "seven_zero", ok: true },
	{ id: "broken", folder: "broken", ok: false }
];

function draft(overrides: Partial<DeckDraft> = {}): DeckDraft {
	return { ...seedDeckDraft(BASE, null), ...overrides };
}

describe("base deck identity and declarations", () => {
	it("builds the namespace:id key and finds either form", () => {
		expect(baseDeckKey(BASE)).toBe("uni:classic");
		expect(findBaseDeck([BASE], "uni:classic")).toBe(BASE);
		expect(findBaseDeck([BASE], "classic")).toBe(BASE);
		expect(findBaseDeck([BASE], "uni:missing")).toBeNull();
	});

	it("uses the settings map, or the declarations as a fallback", () => {
		expect(baseDeckSettings(BASE)).toEqual({ "uni:starting_cards": 7 });
		const declaredOnly = { ...BASE, settings: {} };
		expect(baseDeckSettings(declaredOnly)).toEqual({ "uni:starting_cards": 7 });
		expect(baseDeckSettingDecls(declaredOnly)).toEqual(BASE.setting_decls);
	});

	it("derives declarations from a legacy settings map", () => {
		const legacy = { ...BASE, setting_decls: [] };
		expect(baseDeckSettingDecls(legacy)).toEqual([
			{
				key: "uni:starting_cards",
				mod: "",
				label: "uni:starting_cards",
				unit: "",
				step: 1,
				default: 7
			}
		]);
	});

	it("lists the card kinds in a stable order", () => {
		expect(baseDeckCardKinds(BASE)).toEqual(["uni:blue", "uni:red"]);
		expect(baseDeckCardKinds(null)).toEqual([]);
	});
});

describe("seedDeckDraft", () => {
	it("seeds a new deck from the base cards, settings and mods", () => {
		expect(seedDeckDraft(BASE, null)).toEqual({
			name: "",
			description: "",
			visibility: "private",
			baseKey: "uni:classic",
			mods: ["uni"],
			cards: { "uni:red": 20, "uni:blue": 20 },
			settings: { "uni:starting_cards": 7 }
		});
	});

	it("layers an existing deck's overrides on its base", () => {
		const seeded = seedDeckDraft(BASE, STORED);

		expect(seeded.name).toBe("Chaos Classic");
		expect(seeded.description).toBe("Seven-zero stack.");
		expect(seeded.visibility).toBe("public");
		expect(seeded.mods).toEqual(["uni", "seven_zero"]);
		expect(seeded.cards).toEqual({ "uni:red": 4, "uni:blue": 20 });
		expect(seeded.settings).toEqual({ "uni:starting_cards": 9 });
	});

	it("keeps the stored values when the base deck is gone", () => {
		const seeded = seedDeckDraft(null, STORED);

		expect(seeded.baseKey).toBe("uni:classic");
		expect(seeded.cards).toEqual({ "uni:red": 4 });
		expect(seeded.settings).toEqual({ "uni:starting_cards": 9 });
	});
});

describe("buildDeckPayload", () => {
	it("sends the exact body with empty overrides when nothing changed", () => {
		const payload = buildDeckPayload(
			{
				name: "  Chaos  ",
				description: "  stack  ",
				visibility: "friends",
				baseKey: "uni:classic",
				mods: ["uni", "seven_zero", "uni"],
				cards: { "uni:red": 20, "uni:blue": 20 },
				settings: { "uni:starting_cards": 7 }
			},
			BASE
		);

		expect(payload).toEqual({
			name: "Chaos",
			description: "stack",
			visibility: "friends",
			base_deck: "uni:classic",
			mods: ["seven_zero", "uni"],
			overrides: { cards: {}, settings: {} }
		});
	});

	it("stores only the values that differ from the base", () => {
		const payload = buildDeckPayload(
			{
				...seedDeckDraft(BASE, null),
				name: "Changed",
				cards: { "uni:red": 4, "uni:blue": 20 },
				settings: { "uni:starting_cards": 9 }
			},
			BASE
		);

		expect(payload.overrides).toEqual({
			cards: { "uni:red": 4 },
			settings: { "uni:starting_cards": 9 }
		});
	});

	it("keeps every value when the base is not in the catalog", () => {
		const payload = buildDeckPayload(seedDeckDraft(null, STORED), null);

		expect(payload.base_deck).toBe("uni:classic");
		expect(payload.overrides).toEqual({
			cards: { "uni:red": 4 },
			settings: { "uni:starting_cards": 9 }
		});
	});
});

describe("totalCards", () => {
	it("sums the resolved counts", () => {
		expect(totalCards(draft(), BASE)).toBe(40);
		expect(totalCards(draft({ cards: { "uni:red": 4, "uni:blue": 20 } }), BASE)).toBe(24);
	});

	it("has no total when the base sent no card counts", () => {
		expect(totalCards(draft(), { ...BASE, cards: {} })).toBeNull();
		expect(totalCards(draft(), null)).toBeNull();
	});
});

describe("resolvedCardTotal", () => {
	it("applies stored overrides to the base counts", () => {
		expect(resolvedCardTotal(BASE, {})).toBe(40);
		expect(resolvedCardTotal(BASE, { "uni:red": 4 })).toBe(24);
	});

	it("ignores kinds the base deck does not list", () => {
		expect(resolvedCardTotal(BASE, { "uni:seven": 100 })).toBe(40);
	});

	it("has no total without base counts", () => {
		expect(resolvedCardTotal({ ...BASE, cards: {} }, { "uni:red": 4 })).toBeNull();
		expect(resolvedCardTotal(null, { "uni:red": 4 })).toBeNull();
	});
});

describe("mod availability", () => {
	it("names the selected mods this server cannot supply", () => {
		expect(missingMods(draft({ mods: ["uni", "seven_zero", "broken"] }), CATALOG)).toEqual([
			"broken"
		]);
		expect(missingMods(draft({ mods: ["uni", "gone"] }), CATALOG)).toEqual(["gone"]);
		expect(missingMods(draft({ mods: ["uni"] }), CATALOG)).toEqual([]);
	});

	it("lists required base mods before installed ones", () => {
		expect(modChoices({ ...BASE, mods: ["uni", "gone"] }, CATALOG)).toEqual([
			{ id: "broken", required: false, ok: false },
			{ id: "gone", required: true, ok: false },
			{ id: "seven_zero", required: false, ok: true },
			{ id: "uni", required: true, ok: true }
		]);
	});
});

describe("validateDeckDraft", () => {
	it("requires a name and a base deck", () => {
		expect(validateDeckDraft(draft({ name: " ", baseKey: "" }))).toEqual([
			"name_required",
			"base_required"
		]);
	});

	it("counts code points against both limits", () => {
		expect(validateDeckDraft(draft({ name: "a".repeat(DECK_NAME_LIMIT) }))).toEqual([]);
		expect(validateDeckDraft(draft({ name: "a".repeat(DECK_NAME_LIMIT + 1) }))).toEqual([
			"name_too_long"
		]);
		expect(
			validateDeckDraft(
				draft({ name: "Chaos", description: "a".repeat(DECK_DESCRIPTION_LIMIT + 1) })
			)
		).toEqual(["description_too_long"]);
	});

	it("counts an emoji as one character", () => {
		expect(validateDeckDraft(draft({ name: "😀".repeat(DECK_NAME_LIMIT) }))).toEqual([]);
	});

	it("accepts a complete form", () => {
		expect(validateDeckDraft(draft({ name: "Chaos" }))).toEqual([]);
	});
});

describe("other base decks", () => {
	it("reseeds to another base's own values", () => {
		const seeded = seedDeckDraft(OTHER, null);

		expect(seeded.baseKey).toBe("uni:small");
		expect(seeded.mods).toEqual(["uni", "small_rules"]);
		expect(seeded.cards).toEqual({ "uni:red": 10 });
		expect(totalCards(seeded, OTHER)).toBe(10);
	});
});
