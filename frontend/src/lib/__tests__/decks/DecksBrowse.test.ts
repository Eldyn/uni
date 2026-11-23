// The Decks browse screen: the three disjoint tabs, search, visibility
// filter, slot counter, unlock price, code entry and every state panel.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, within } from "@testing-library/svelte";
import DecksBrowse from "$components/decks/DecksBrowse.svelte";
import type { DeckRow, DeckSlots } from "$stores/decksStore.svelte";

function deck(overrides: Partial<DeckRow> = {}): DeckRow {
	return {
		deck_id: 1,
		name: "Chaos Classic",
		description: "Seven-zero stack.",
		visibility: "private",
		base_deck: "uni:classic",
		mods: ["uni", "seven_zero"],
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

const OWN = deck({ deck_id: 1, name: "Own deck" });
const FRIEND = deck({
	deck_id: 2,
	name: "Friend deck",
	owned: false,
	visibility: "friends",
	owner: "amico"
});
const PUBLIC = deck({
	deck_id: 3,
	name: "Public deck",
	owned: false,
	visibility: "public",
	owner: "rival",
	availability: { ok: false, missing_mods: ["seven_zero", "draw_stacking"] }
});

const SLOTS: DeckSlots = {
	used: 2,
	available: 1,
	slots: 3,
	max_slots: 5,
	next_price: 100,
	card_limit: 1024
};

const noop = () => {};

function props(overrides: Record<string, unknown> = {}) {
	return {
		decks: [] as DeckRow[],
		status: "ready" as const,
		failure: null,
		slots: SLOTS as DeckSlots | null,
		slotsStatus: "ready" as const,
		isGuest: false,
		onretry: noop,
		onunlock: noop,
		onopen: noop,
		onopencode: noop,
		oncreate: noop,
		...overrides
	};
}

describe("DecksBrowse", () => {
	beforeEach(() => {
		vi.restoreAllMocks();
	});

	it("shows the three scopes with their counts", () => {
		render(DecksBrowse, props({ decks: [OWN, FRIEND, PUBLIC] }));

		expect(screen.getByRole("tab", { name: /Own/ })).toHaveTextContent("1");
		expect(screen.getByRole("tab", { name: /Friends/ })).toHaveTextContent("1");
		expect(screen.getByRole("tab", { name: /Public/ })).toHaveTextContent("1");
		expect(screen.getByRole("tab", { name: /Own/ })).toHaveAttribute("aria-selected", "true");
	});

	it("switches tabs without repeating a deck", async () => {
		render(DecksBrowse, props({ decks: [OWN, FRIEND, PUBLIC] }));

		expect(screen.getByText("Own deck")).toBeInTheDocument();
		expect(screen.queryByText("Public deck")).not.toBeInTheDocument();

		await fireEvent.click(screen.getByRole("tab", { name: /Public/ }));

		expect(screen.getByText("Public deck")).toBeInTheDocument();
		expect(screen.queryByText("Own deck")).not.toBeInTheDocument();
	});

	it("renders every requested row field", () => {
		render(DecksBrowse, props({ decks: [OWN] }));

		const list = within(screen.getByRole("list", { name: "Decks" }));
		expect(list.getByText("Own deck")).toBeInTheDocument();
		expect(list.getByText("Seven-zero stack.")).toBeInTheDocument();
		expect(list.getByText("by eldyn")).toBeInTheDocument();
		expect(list.getByText("Base: uni:classic")).toBeInTheDocument();
		expect(list.getByText("Mods: 2")).toBeInTheDocument();
		expect(list.getByText("Playable")).toBeInTheDocument();
		expect(list.getByText("Private")).toBeInTheDocument();
	});

	it("marks a shared deck and shows its missing mods count", async () => {
		render(DecksBrowse, props({ decks: [deck({ shared: true }), PUBLIC] }));

		expect(screen.getByText("Shared")).toBeInTheDocument();

		await fireEvent.click(screen.getByRole("tab", { name: /Public/ }));
		expect(screen.getByText("Missing 2")).toBeInTheDocument();
	});

	it("opens a deck from its row", async () => {
		const onopen = vi.fn();
		render(DecksBrowse, props({ decks: [OWN], onopen }));

		await fireEvent.click(screen.getByText("Own deck"));

		expect(onopen).toHaveBeenCalledWith(1);
	});

	it("filters by the search field and the visibility filter", async () => {
		render(DecksBrowse, props({ decks: [OWN, deck({ deck_id: 4, name: "Second" })] }));

		await fireEvent.input(screen.getByPlaceholderText("Search decks"), {
			target: { value: "second" }
		});
		expect(screen.queryByText("Own deck")).not.toBeInTheDocument();
		expect(screen.getByText("Second")).toBeInTheDocument();

		await fireEvent.change(screen.getByLabelText("Visibility"), {
			target: { value: "public" }
		});
		expect(screen.queryByText("Second")).not.toBeInTheDocument();
		expect(screen.getByText("No decks match these filters.")).toBeInTheDocument();

		await fireEvent.click(screen.getByRole("button", { name: "Clear filters" }));
		expect(screen.getByText("Own deck")).toBeInTheDocument();
	});

	it("shows the empty state of the open tab", async () => {
		render(DecksBrowse, props({ decks: [] }));

		expect(screen.getByText("No decks yet")).toBeInTheDocument();
		expect(screen.getByText("Decks you save from a lobby will appear here.")).toBeInTheDocument();

		await fireEvent.click(screen.getByRole("tab", { name: /Friends/ }));
		expect(screen.getByText("No friends' decks")).toBeInTheDocument();

		await fireEvent.click(screen.getByRole("tab", { name: /Public/ }));
		expect(screen.getByText("No public decks")).toBeInTheDocument();
	});

	it("shows the loading, unavailable and error states", async () => {
		const { unmount } = render(DecksBrowse, props({ status: "loading" }));
		expect(screen.getByText("Loading decks…")).toBeInTheDocument();
		unmount();

		render(DecksBrowse, props({ status: "unavailable" }));
		expect(screen.getByText("Decks unavailable")).toBeInTheDocument();
	});

	it("shows the server detail on an error and retries", async () => {
		const onretry = vi.fn();
		render(
			DecksBrowse,
			props({
				status: "error",
				failure: { ok: false, code: "network", detail: "connection lost" },
				onretry
			})
		);

		expect(screen.getByText("connection lost")).toBeInTheDocument();
		await fireEvent.click(screen.getByRole("button", { name: "Retry" }));
		expect(onretry).toHaveBeenCalledTimes(1);
	});

	it("offers sign-in to an expired session", () => {
		render(DecksBrowse, props({ status: "unauthorized" }));

		expect(screen.getByText("Sign in to see your decks")).toBeInTheDocument();
		expect(screen.getByRole("button", { name: "Sign in" })).toBeInTheDocument();
	});

	it("shows the slot counter and the server's unlock price", async () => {
		const onunlock = vi.fn();
		render(DecksBrowse, props({ slots: SLOTS, onunlock }));

		expect(screen.getByText("2 / 3 slots used")).toBeInTheDocument();
		expect(screen.getByText("5 max")).toBeInTheDocument();

		await fireEvent.click(screen.getByRole("button", { name: "Unlock slot 4 — 100 Blanks" }));
		expect(onunlock).toHaveBeenCalledTimes(1);
	});

	it("says every slot is unlocked when the server sends no price", () => {
		render(
			DecksBrowse,
			props({
				slots: {
					used: 5,
					available: 0,
					slots: 5,
					max_slots: 5,
					next_price: null,
					card_limit: 1024
				}
			})
		);

		expect(screen.getByText("All 5 slots unlocked")).toBeInTheDocument();
		expect(screen.queryByRole("button", { name: /Unlock slot/ })).not.toBeInTheDocument();
	});

	it("tells a guest to sign in instead of showing slots", () => {
		render(DecksBrowse, props({ isGuest: true, slots: null, slotsStatus: "guest" }));

		expect(screen.getByText(/Sign in to save, copy and share decks/)).toBeInTheDocument();
		expect(screen.queryByText(/slots used/)).not.toBeInTheDocument();
	});

	it("opens the create editor from the browse screen", async () => {
		const oncreate = vi.fn();
		render(DecksBrowse, props({ decks: [OWN], oncreate }));

		await fireEvent.click(screen.getByRole("button", { name: "New deck" }));

		expect(oncreate).toHaveBeenCalledTimes(1);
	});

	it("hides the create entry from a guest", () => {
		render(DecksBrowse, props({ isGuest: true, slots: null, slotsStatus: "guest" }));

		expect(screen.queryByRole("button", { name: "New deck" })).not.toBeInTheDocument();
	});

	it("validates the share code before opening it", async () => {
		const onopencode = vi.fn();
		render(DecksBrowse, props({ onopencode }));

		await fireEvent.input(screen.getByLabelText("Deck share code"), {
			target: { value: "nope" }
		});
		await fireEvent.click(screen.getByRole("button", { name: "Open deck" }));
		expect(screen.getByRole("alert")).toHaveTextContent("A share code is 8 characters");
		expect(onopencode).not.toHaveBeenCalled();

		await fireEvent.input(screen.getByLabelText("Deck share code"), {
			target: { value: "abcd2345" }
		});
		await fireEvent.click(screen.getByRole("button", { name: "Open deck" }));
		expect(onopencode).toHaveBeenCalledWith("ABCD2345");
	});
});
