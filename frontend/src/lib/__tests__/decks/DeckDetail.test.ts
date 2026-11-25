// The deck detail: every field, the availability list, the copy action and
// the owner's edit, delete and share entries. A hidden deck is a plain
// not-found state, never a private one.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor } from "@testing-library/svelte";
import DeckDetail from "$components/decks/DeckDetail.svelte";
import type { DeckBaseDeck, DeckRow, DeckSlots } from "$stores/decksStore.svelte";

const store = vi.hoisted(() => ({
	getDeck: vi.fn(),
	getDeckByCode: vi.fn(),
	copyDeck: vi.fn(),
	copySharedDeck: vi.fn(),
	deleteDeck: vi.fn(),
	loadBaseDecks: vi.fn(),
	loadSlots: vi.fn(),
	mintShareCode: vi.fn(),
	revokeShareCode: vi.fn()
}));

vi.mock("$stores/decksStore.svelte", () => ({
	storeDecks: store,
	newDeckRequestId: () => "req-1"
}));

const DECK: DeckRow = {
	deck_id: 1,
	name: "Chaos Classic",
	description: "Seven-zero stack with a small hand.",
	visibility: "private",
	base_deck: "uni:classic",
	mods: ["uni", "seven_zero"],
	overrides: { cards: { "uni:seven": 4 }, settings: { "uni:starting_cards": 9 } },
	copy_of: null,
	shared: false,
	owned: true,
	owner: "eldyn",
	availability: { ok: true, missing_mods: [] },
	created_s: 1_760_000_000,
	updated_s: 1_760_000_100
};

const BASE: DeckBaseDeck = {
	id: "classic",
	name: "Classic",
	namespace: "uni",
	mods: ["uni"],
	cards: { "uni:seven": 20, "uni:blue": 20 },
	settings: {},
	valid: true,
	setting_decls: []
};

const SLOTS: DeckSlots = {
	used: 1,
	available: 2,
	slots: 3,
	max_slots: 5,
	next_price: 100,
	card_limit: 1024
};

const noop = () => {};

function props(overrides: Record<string, unknown> = {}) {
	return {
		deckId: 1,
		onback: noop,
		onedit: noop,
		ondeleted: noop,
		oncopied: noop,
		...overrides
	};
}

function ok(deck: DeckRow) {
	return Promise.resolve({ ok: true as const, data: deck });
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

function deferred<T>() {
	let resolve!: (value: T) => void;
	const promise = new Promise<T>((done) => {
		resolve = done;
	});
	return { promise, resolve };
}

describe("DeckDetail", () => {
	beforeEach(() => {
		vi.resetAllMocks();
		store.loadBaseDecks.mockReturnValue(Promise.resolve({ ok: true as const, data: [BASE] }));
		store.loadSlots.mockReturnValue(Promise.resolve({ ok: true as const, data: SLOTS }));
	});

	it("renders every deck field", async () => {
		store.getDeck.mockReturnValue(ok(DECK));
		render(DeckDetail, props());

		await waitFor(() => expect(screen.getByText("Chaos Classic")).toBeInTheDocument());

		expect(screen.getByText("Seven-zero stack with a small hand.")).toBeInTheDocument();
		expect(screen.getByText("eldyn")).toBeInTheDocument();
		expect(screen.getAllByText("Private")[0]).toBeInTheDocument();
		expect(screen.getByText("uni:classic")).toBeInTheDocument();
		expect(screen.getByText("seven_zero")).toBeInTheDocument();
		expect(screen.getByText("Playable")).toBeInTheDocument();
		expect(screen.getByText("Every required mod is available.")).toBeInTheDocument();
		expect(screen.getByText("1 card overrides · 1 setting overrides")).toBeInTheDocument();
		expect(screen.getByText("Card total")).toBeInTheDocument();
		expect(screen.getByText("24 / 1024 cards")).toBeInTheDocument();
		expect(screen.getByRole("button", { name: "Copy deck" })).toBeEnabled();
	});

	it("shows the total without a fake limit on an older server", async () => {
		store.getDeck.mockReturnValue(ok(DECK));
		store.loadSlots.mockReturnValue(
			Promise.resolve({ ok: true as const, data: { ...SLOTS, card_limit: null } })
		);
		render(DeckDetail, props());

		await waitFor(() => expect(screen.getByText("24 cards")).toBeInTheDocument());
		expect(screen.queryByText(/\/ \d+ cards/)).not.toBeInTheDocument();
	});

	it("shows a dash when the base deck counts are unknown", async () => {
		store.getDeck.mockReturnValue(ok(DECK));
		store.loadBaseDecks.mockReturnValue(Promise.resolve({ ok: true as const, data: [] }));
		render(DeckDetail, props());

		await waitFor(() => expect(screen.getByText("Chaos Classic")).toBeInTheDocument());
		expect(screen.getByText("—")).toBeInTheDocument();
		expect(screen.queryByText(/1024/)).not.toBeInTheDocument();
	});

	it("warns when the deck is over the server card limit", async () => {
		store.getDeck.mockReturnValue(ok(DECK));
		store.loadSlots.mockReturnValue(
			Promise.resolve({ ok: true as const, data: { ...SLOTS, card_limit: 20 } })
		);
		render(DeckDetail, props());

		const usage = await screen.findByText("24 / 20 cards");
		expect(usage).toHaveAttribute("data-over-limit", "true");
		expect(screen.getByRole("alert")).toHaveTextContent(
			"Over the 20-card limit. The server will refuse this deck."
		);
	});

	it("renders a hidden or deleted deck as plain not found", async () => {
		store.getDeck.mockReturnValue(fail("not_found", "deck not found", 404));
		render(DeckDetail, props());

		await waitFor(() => expect(screen.getByText("Deck not found")).toBeInTheDocument());

		expect(
			screen.getByText("This deck does not exist or is no longer available.")
		).toBeInTheDocument();
		expect(screen.queryByText(/private/i)).not.toBeInTheDocument();
		expect(screen.queryByText("Chaos Classic")).not.toBeInTheDocument();
		expect(screen.queryByRole("button", { name: "Copy deck" })).not.toBeInTheDocument();
	});

	it("lists the missing mods and blocks the copy", async () => {
		store.getDeck.mockReturnValue(
			ok({
				...DECK,
				availability: { ok: false, missing_mods: ["seven_zero", "draw_stacking"] }
			})
		);
		render(DeckDetail, props());

		await waitFor(() => expect(screen.getByText("Missing mods")).toBeInTheDocument());
		expect(
			screen.getByText(
				"This account does not have these mods, so this deck cannot be used or copied."
			)
		).toBeInTheDocument();
		expect(screen.getByText("draw_stacking")).toBeInTheDocument();
		expect(screen.getAllByText("needs this mod")).toHaveLength(2);
		expect(screen.getByRole("button", { name: "Copy deck" })).toBeDisabled();
	});

	it("chips every missing id of a refused copy", async () => {
		store.getDeck.mockReturnValue(ok(DECK));
		store.copyDeck.mockReturnValue(fail("missing_mods", "", 403, ["seven_zero", "draw_stacking"]));
		render(DeckDetail, props());
		await waitFor(() => expect(screen.getByText("Chaos Classic")).toBeInTheDocument());

		await fireEvent.click(screen.getByRole("button", { name: "Copy deck" }));

		await waitFor(() => expect(screen.getAllByText("needs this mod")).toHaveLength(2));
		expect(screen.getAllByText("seven_zero").length).toBeGreaterThan(0);
		expect(screen.getByText("draw_stacking")).toBeInTheDocument();
	});

	it("shows the owner actions only on an owned deck", async () => {
		store.getDeck.mockReturnValue(ok(DECK));
		const { unmount } = render(DeckDetail, props());
		await waitFor(() => expect(screen.getByText("Chaos Classic")).toBeInTheDocument());

		expect(screen.getByRole("button", { name: "Edit deck" })).toBeInTheDocument();
		expect(screen.getByRole("button", { name: "Share" })).toBeInTheDocument();
		expect(screen.getByRole("button", { name: "Delete deck" })).toBeInTheDocument();
		unmount();

		store.getDeck.mockReturnValue(ok({ ...DECK, owned: false }));
		render(DeckDetail, props());
		await waitFor(() => expect(screen.getByText("Chaos Classic")).toBeInTheDocument());

		expect(screen.queryByRole("button", { name: "Edit deck" })).not.toBeInTheDocument();
		expect(screen.queryByRole("button", { name: "Delete deck" })).not.toBeInTheDocument();
	});

	it("copies a visible deck and reports the new deck", async () => {
		store.getDeck.mockReturnValue(ok(DECK));
		store.copyDeck.mockReturnValue(ok({ ...DECK, deck_id: 8, name: "Chaos Classic (copy)" }));
		const oncopied = vi.fn();
		render(DeckDetail, props({ oncopied }));
		await waitFor(() => expect(screen.getByText("Chaos Classic")).toBeInTheDocument());

		await fireEvent.click(screen.getByRole("button", { name: "Copy deck" }));

		await waitFor(() => expect(oncopied).toHaveBeenCalledWith(8));
		expect(store.copyDeck).toHaveBeenCalledWith(1);
	});

	it("opens a code-shared deck and copies it through the code", async () => {
		store.getDeckByCode.mockReturnValue(ok({ ...DECK, owned: false }));
		store.copySharedDeck.mockReturnValue(ok({ ...DECK, deck_id: 9 }));
		const oncopied = vi.fn();
		render(DeckDetail, props({ deckId: null, shareCode: "ABCD2345", oncopied }));

		await waitFor(() => expect(screen.getByText("Chaos Classic")).toBeInTheDocument());
		expect(store.getDeckByCode).toHaveBeenCalledWith("ABCD2345");
		expect(store.getDeck).not.toHaveBeenCalled();

		await fireEvent.click(screen.getByRole("button", { name: "Copy deck" }));
		await waitFor(() => expect(oncopied).toHaveBeenCalledWith(9));
		expect(store.copySharedDeck).toHaveBeenCalledWith("ABCD2345");
	});

	it("explains a full slot set when the copy is refused", async () => {
		store.getDeck.mockReturnValue(ok(DECK));
		store.copyDeck.mockReturnValue(fail("slots_full", "", 409));
		render(DeckDetail, props());
		await waitFor(() => expect(screen.getByText("Chaos Classic")).toBeInTheDocument());

		await fireEvent.click(screen.getByRole("button", { name: "Copy deck" }));

		await waitFor(() =>
			expect(
				screen.getByText("No free slots. Delete a deck or unlock another slot.")
			).toBeInTheDocument()
		);
	});

	it("opens the editor entry point", async () => {
		store.getDeck.mockReturnValue(ok(DECK));
		const onedit = vi.fn();
		render(DeckDetail, props({ onedit }));
		await waitFor(() => expect(screen.getByText("Chaos Classic")).toBeInTheDocument());

		await fireEvent.click(screen.getByRole("button", { name: "Edit deck" }));
		expect(onedit).toHaveBeenCalledWith(1);
	});

	it("opens the share dialog with its view-and-copy explanation", async () => {
		store.getDeck.mockReturnValue(ok(DECK));
		render(DeckDetail, props());
		await waitFor(() => expect(screen.getByText("Chaos Classic")).toBeInTheDocument());

		await fireEvent.click(screen.getByRole("button", { name: "Share" }));

		expect(screen.getByRole("heading", { name: "Share deck" })).toBeInTheDocument();
		expect(screen.getByText(/view and copy this deck/)).toBeInTheDocument();
		expect(screen.getByRole("button", { name: "Create share code" })).toBeInTheDocument();
	});

	it("shows the deck of the newest id when an older load answers last", async () => {
		const first = deferred<Awaited<ReturnType<typeof ok>>>();
		const second = deferred<Awaited<ReturnType<typeof ok>>>();
		store.getDeck.mockReturnValueOnce(first.promise).mockReturnValueOnce(second.promise);
		const view = render(DeckDetail, props({ deckId: 1 }));
		await waitFor(() => expect(store.getDeck).toHaveBeenCalledWith(1));

		await view.rerender(props({ deckId: 2 }));
		await waitFor(() => expect(store.getDeck).toHaveBeenCalledWith(2));
		second.resolve({ ok: true, data: { ...DECK, deck_id: 2, name: "Second Deck" } });
		await waitFor(() => expect(screen.getByText("Second Deck")).toBeInTheDocument());
		first.resolve({ ok: true, data: { ...DECK, deck_id: 1, name: "First Deck" } });
		await new Promise((resolve) => setTimeout(resolve, 50));

		expect(screen.getByText("Second Deck")).toBeInTheDocument();
		expect(screen.queryByText("First Deck")).not.toBeInTheDocument();
	});
});
