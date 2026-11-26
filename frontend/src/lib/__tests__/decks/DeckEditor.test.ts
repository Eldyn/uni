// The deck editor: base seeding, validation, the exact create and update
// bodies, missing mods, the card total and the server's 422 and 403 answers.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor, within } from "@testing-library/svelte";
import DeckEditor from "$components/decks/DeckEditor.svelte";
import type { DeckBaseDeck, DeckModRow, DeckRow } from "$stores/decksStore.svelte";

const store = vi.hoisted(() => ({
	getDeck: vi.fn(),
	loadBaseDecks: vi.fn(),
	loadModCatalog: vi.fn(),
	loadSlots: vi.fn(),
	createDeck: vi.fn(),
	updateDeck: vi.fn()
}));

vi.mock("$stores/decksStore.svelte", () => ({
	storeDecks: store
}));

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
	mods: ["uni", "small_rules"],
	cards: { "uni:red": 10 },
	settings: { "uni:starting_cards": 5 }
};

const MODS: DeckModRow[] = [
	{ id: "uni", folder: "uni", ok: true },
	{ id: "seven_zero", folder: "seven_zero", ok: true },
	{ id: "broken", folder: "broken", ok: false }
];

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
	created_s: 1_760_000_000,
	updated_s: 1_760_000_100
};

const noop = () => {};

function props(overrides: Record<string, unknown> = {}) {
	return { deckId: null, onback: noop, onsaved: noop, ...overrides };
}

function ok<T>(data: T) {
	return Promise.resolve({ ok: true as const, data });
}

function fail(code: string, detail = "", status = 400, missingMods?: string[]) {
	return Promise.resolve({
		ok: false as const,
		code,
		detail,
		status,
		...(missingMods === undefined ? {} : { missing_mods: missingMods })
	});
}

async function createReady(overrides: Record<string, unknown> = {}) {
	const result = render(DeckEditor, props(overrides));
	await screen.findByRole("heading", { name: "New deck" });
	return result;
}

describe("DeckEditor", () => {
	beforeEach(() => {
		vi.resetAllMocks();
		store.loadBaseDecks.mockReturnValue(ok([BASE, OTHER]));
		store.loadModCatalog.mockReturnValue(ok(MODS));
		store.loadSlots.mockReturnValue(
			ok({
				used: 2,
				available: 1,
				slots: 3,
				max_slots: 5,
				next_price: 100,
				card_limit: 1024
			})
		);
		store.getDeck.mockReturnValue(ok(STORED));
		store.createDeck.mockReturnValue(ok({ ...STORED, deck_id: 12, name: "Chaos" }));
		store.updateDeck.mockReturnValue(ok(STORED));
	});

	it("seeds a new deck from the base deck", async () => {
		await createReady();

		expect(screen.getByLabelText("Deck name")).toHaveValue("");
		expect(screen.getByLabelText("Base deck")).toHaveValue("uni:classic");
		expect(screen.getByText("40 / 1024 cards")).toBeInTheDocument();
		expect(screen.getByLabelText("Count of uni:red")).toHaveValue(20);
		expect(screen.getByLabelText("Starting cards")).toHaveValue("7");
		expect(screen.getByRole("checkbox", { name: /uni Required/ })).toBeChecked();
		expect(screen.getByRole("checkbox", { name: /uni Required/ })).toBeDisabled();
		expect(screen.getByRole("checkbox", { name: /seven_zero/ })).not.toBeChecked();
		expect(screen.getByRole("checkbox", { name: /broken/ })).toBeDisabled();
	});

	it("puts the starting hand slider first and sends a per-colour change", async () => {
		const colourBase: DeckBaseDeck = {
			...BASE,
			cards: { "uni:red_1": 2, "uni:blue_1": 2 },
			settings: { "uni:count_zeros": 1, "uni:starting_cards": 7 },
			setting_decls: [
				{ key: "uni:count_zeros", mod: "uni", label: "Zeros", unit: "", step: 1, default: 1 },
				...BASE.setting_decls
			]
		};
		store.loadBaseDecks.mockReturnValue(ok([colourBase]));
		await createReady();

		const sliders = screen.getAllByRole("slider");
		expect(sliders[0]).toHaveAccessibleName("Starting cards");
		expect(sliders[1]).toHaveAccessibleName("Zeros");

		await fireEvent.click(screen.getByRole("button", { name: "One more 1 per colour" }));
		expect(screen.getByText("6 / 1024 cards")).toBeInTheDocument();
		await fireEvent.input(screen.getByLabelText("Deck name"), { target: { value: "Colours" } });
		await fireEvent.click(screen.getByRole("button", { name: "Save deck" }));
		await waitFor(() => expect(store.createDeck).toHaveBeenCalled());
		expect(store.createDeck.mock.calls[0][0].overrides.cards).toEqual({
			"uni:red_1": 3,
			"uni:blue_1": 3
		});
	});

	it("shows the total without a fake limit on an older server", async () => {
		store.loadSlots.mockReturnValue(
			ok({ used: 2, available: 1, slots: 3, max_slots: 5, next_price: 100, card_limit: null })
		);
		await createReady();

		expect(document.querySelector(".deck-editor-total")).toHaveTextContent("40 cards");
		expect(screen.queryByText(/\/ \d+ cards/)).not.toBeInTheDocument();
	});

	it("warns when the resolved total is over the server limit", async () => {
		store.loadSlots.mockReturnValue(
			ok({ used: 2, available: 1, slots: 3, max_slots: 5, next_price: 100, card_limit: 30 })
		);
		await createReady();

		const usage = screen.getByText("40 / 30 cards");
		expect(usage).toHaveAttribute("data-over-limit", "true");
		expect(
			screen.getByText("Over the 30-card limit. The server will refuse this deck.")
		).toBeInTheDocument();
	});

	it("reseeds the cards and mods when another base deck is chosen", async () => {
		await createReady();

		await fireEvent.change(screen.getByLabelText("Base deck"), {
			target: { value: "uni:small" }
		});

		expect(screen.getByText("10 / 1024 cards")).toBeInTheDocument();
		expect(screen.getByLabelText("Count of uni:red")).toHaveValue(10);
		expect(screen.queryByLabelText("Count of uni:blue")).not.toBeInTheDocument();
		expect(screen.getByRole("checkbox", { name: /small_rules Required/ })).toBeChecked();
	});

	it("refuses to send a deck with no name", async () => {
		await createReady();

		await fireEvent.click(screen.getByRole("button", { name: "Save deck" }));

		expect(screen.getByText("Give the deck a name.")).toBeInTheDocument();
		expect(store.createDeck).not.toHaveBeenCalled();
	});

	it("creates with the exact payload, the changed counts and the sorted mods", async () => {
		const onsaved = vi.fn();
		await createReady({ onsaved });

		await fireEvent.input(screen.getByLabelText("Deck name"), {
			target: { value: "Chaos" }
		});
		await fireEvent.input(screen.getByLabelText("Description"), {
			target: { value: "A stack deck" }
		});
		await fireEvent.click(screen.getByRole("button", { name: "One more uni:red" }));
		await fireEvent.click(screen.getByRole("checkbox", { name: /seven_zero/ }));
		await fireEvent.click(screen.getByRole("radio", { name: "Public" }));

		await fireEvent.click(screen.getByRole("button", { name: "Save deck" }));

		await waitFor(() => expect(store.createDeck).toHaveBeenCalledTimes(1));
		expect(store.createDeck).toHaveBeenCalledWith({
			name: "Chaos",
			description: "A stack deck",
			visibility: "public",
			base_deck: "uni:classic",
			mods: ["seven_zero", "uni"],
			overrides: { cards: { "uni:red": 21 }, settings: {} }
		});
		expect(onsaved).toHaveBeenCalledWith(12);
	});

	it("renders the exact body in the submission preview", async () => {
		await createReady();

		await fireEvent.input(screen.getByLabelText("Deck name"), {
			target: { value: "Chaos" }
		});

		const preview = screen.getByLabelText("Submission preview");
		expect(preview).toHaveTextContent('"name": "Chaos"');
		expect(preview).toHaveTextContent('"base_deck": "uni:classic"');
		expect(preview).toHaveTextContent('"cards": {}');
	});

	it("updates an owned deck with its stored overrides", async () => {
		const onsaved = vi.fn();
		render(DeckEditor, props({ deckId: 7, onsaved }));
		await screen.findByRole("heading", { name: "Deck editor" });

		expect(screen.getByLabelText("Deck name")).toHaveValue("Chaos Classic");
		expect(screen.getByText("24 / 1024 cards")).toBeInTheDocument();
		expect(screen.getByLabelText("Count of uni:red")).toHaveValue(4);
		expect(screen.getByLabelText("Starting cards")).toHaveValue("9");

		await fireEvent.input(screen.getByLabelText("Deck name"), {
			target: { value: "Renamed" }
		});
		await fireEvent.click(screen.getByRole("button", { name: "Save deck" }));

		await waitFor(() => expect(store.updateDeck).toHaveBeenCalledWith(7, expect.anything()));
		expect(store.updateDeck).toHaveBeenCalledWith(7, {
			name: "Renamed",
			description: "Seven-zero stack.",
			visibility: "public",
			base_deck: "uni:classic",
			mods: ["seven_zero", "uni"],
			overrides: {
				cards: { "uni:red": 4 },
				settings: { "uni:starting_cards": 9 }
			}
		});
		expect(store.createDeck).not.toHaveBeenCalled();
		expect(onsaved).toHaveBeenCalledWith(7);
	});

	it("shows the missing mods and blocks the save", async () => {
		store.loadBaseDecks.mockReturnValue(ok([{ ...BASE, mods: ["uni", "gone"] }]));
		await createReady();

		expect(screen.getByText("Missing mods")).toBeInTheDocument();
		expect(within(screen.getByRole("alert")).getByText("gone")).toBeInTheDocument();
		expect(
			screen.getByText("Install or enable these mods before you save this deck.")
		).toBeInTheDocument();
		expect(screen.getByRole("button", { name: "Save deck" })).toBeDisabled();
	});

	it("shows a 422 card-limit detail and marks the card panel", async () => {
		store.createDeck.mockReturnValue(
			fail("invalid_input", "deck has 2000 cards; the limit is 1024", 422)
		);
		await createReady();
		await fireEvent.input(screen.getByLabelText("Deck name"), {
			target: { value: "Huge" }
		});

		await fireEvent.click(screen.getByRole("button", { name: "Save deck" }));

		await waitFor(() =>
			expect(screen.getByText("The server refused these deck values.")).toBeInTheDocument()
		);
		expect(screen.getByText(/deck has 2000 cards; the limit is 1024/)).toBeInTheDocument();
		expect(
			screen.getByText("The deck is over the card limit. Lower some counts and save again.")
		).toBeInTheDocument();
	});

	it("saves an over-limit deck and shows the server's 400 card-limit answer", async () => {
		store.loadSlots.mockReturnValue(
			ok({ used: 2, available: 1, slots: 3, max_slots: 5, next_price: 100, card_limit: 30 })
		);
		store.createDeck.mockReturnValue(
			fail("invalid_input", "deck has 40 cards; the limit is 30", 400)
		);
		await createReady();
		await fireEvent.input(screen.getByLabelText("Deck name"), {
			target: { value: "Huge" }
		});

		const save = screen.getByRole("button", { name: "Save deck" });
		expect(save).toBeEnabled();
		await fireEvent.click(save);

		await waitFor(() => expect(store.createDeck).toHaveBeenCalledTimes(1));
		expect(screen.getByText("The server refused these deck values.")).toBeInTheDocument();
		expect(screen.getByText(/deck has 40 cards; the limit is 30/)).toBeInTheDocument();
		expect(
			screen.getByText("The deck is over the card limit. Lower some counts and save again.")
		).toBeInTheDocument();
	});

	it("marks the settings panel when the server names a setting", async () => {
		store.createDeck.mockReturnValue(
			fail("invalid_input", "setting 'uni:starting_cards' is not declared by the base deck", 422)
		);
		await createReady();
		await fireEvent.input(screen.getByLabelText("Deck name"), {
			target: { value: "Bad setting" }
		});

		await fireEvent.click(screen.getByRole("button", { name: "Save deck" }));

		await waitFor(() =>
			expect(
				screen.getByText("The server rejected a setting value. Check its allowed range.")
			).toBeInTheDocument()
		);
		expect(screen.getByText(/setting 'uni:starting_cards' is not declared/)).toBeInTheDocument();
	});

	it("lists the mod ids of a refused 403", async () => {
		store.createDeck.mockReturnValue(
			fail("missing_mods", "the deck needs mods this account does not own", 403, [
				"seven_zero",
				"draw_stacking"
			])
		);
		await createReady();
		await fireEvent.input(screen.getByLabelText("Deck name"), {
			target: { value: "Needs a mod" }
		});
		await fireEvent.click(screen.getByRole("checkbox", { name: /seven_zero/ }));

		await fireEvent.click(screen.getByRole("button", { name: "Save deck" }));

		await waitFor(() =>
			expect(
				screen.getByText("This account does not have every mod the deck needs.")
			).toBeInTheDocument()
		);
		expect(screen.getByText("draw_stacking")).toBeInTheDocument();
		expect(screen.getAllByText("needs this mod")).toHaveLength(2);
	});

	it("shows a pending save until the server answers", async () => {
		let resolve: (value: unknown) => void = () => {};
		store.createDeck.mockReturnValue(
			new Promise((done) => {
				resolve = done;
			})
		);
		const onsaved = vi.fn();
		await createReady({ onsaved });
		await fireEvent.input(screen.getByLabelText("Deck name"), {
			target: { value: "Chaos" }
		});

		await fireEvent.click(screen.getByRole("button", { name: "Save deck" }));

		expect(screen.getByRole("button", { name: "Saving…" })).toBeDisabled();
		expect(onsaved).not.toHaveBeenCalled();

		resolve({ ok: true, data: { ...STORED, deck_id: 12 } });
		await waitFor(() => expect(onsaved).toHaveBeenCalledWith(12));
	});

	it("renders a missing deck as plain not found", async () => {
		store.getDeck.mockReturnValue(fail("not_found", "", 404));
		render(DeckEditor, props({ deckId: 7 }));

		await waitFor(() => expect(screen.getByText("Deck not found")).toBeInTheDocument());
		expect(
			screen.getByText("This deck does not exist or is no longer available.")
		).toBeInTheDocument();
		expect(screen.queryByLabelText("Deck name")).not.toBeInTheDocument();
	});

	it("says when the base deck is no longer in the catalog", async () => {
		store.loadBaseDecks.mockReturnValue(ok([OTHER]));
		render(DeckEditor, props({ deckId: 7 }));
		await screen.findByRole("heading", { name: "Deck editor" });

		expect(
			screen.getByText(
				"This deck's base deck is not in the server catalog. Its cards and settings cannot be shown until the mod returns."
			)
		).toBeInTheDocument();
		expect(screen.getByText("—")).toBeInTheDocument();
	});
});
