// The Decks browse screen: the three tabs, server-side search and visibility
// filter, the pager, slot counter, unlock price, code entry and every state panel.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, within } from "@testing-library/svelte";
import DecksBrowse from "$components/decks/DecksBrowse.svelte";
import type { DeckListQuery, DeckRow, DeckSlots } from "$stores/decksStore.svelte";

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
		total: 0,
		offset: 0,
		pageSize: 50,
		onquery: (_query: DeckListQuery) => {},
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

	it("shows the three scopes and the total of the open one", () => {
		render(DecksBrowse, props({ decks: [OWN], total: 7 }));

		expect(screen.getByRole("tab", { name: /Own/ })).toHaveTextContent("7");
		expect(screen.getByRole("tab", { name: /Own/ })).toHaveAttribute("aria-selected", "true");
		expect(screen.getByRole("tab", { name: /Friends/ })).toHaveAttribute("aria-selected", "false");
		expect(screen.getByRole("tab", { name: /Public/ })).toHaveAttribute("aria-selected", "false");
	});

	it("asks for the first page of a tab when it is chosen", async () => {
		const onquery = vi.fn();
		render(DecksBrowse, props({ decks: [OWN], total: 1, offset: 100, onquery }));

		await fireEvent.click(screen.getByRole("tab", { name: /Public/ }));

		expect(onquery).toHaveBeenLastCalledWith({
			scope: "public",
			query: "",
			visibility: undefined,
			limit: 50,
			offset: 0
		});
		expect(screen.getByRole("tab", { name: /Public/ })).toHaveAttribute("aria-selected", "true");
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
		render(DecksBrowse, props({ decks: [deck({ shared: true }), PUBLIC], total: 2 }));

		expect(screen.getByText("Shared")).toBeInTheDocument();
		expect(screen.getByText("Missing 2")).toBeInTheDocument();
	});

	it("opens a deck from its row", async () => {
		const onopen = vi.fn();
		render(DecksBrowse, props({ decks: [OWN], onopen }));

		await fireEvent.click(screen.getByText("Own deck"));

		expect(onopen).toHaveBeenCalledWith(1);
	});

	it("sends the search after a pause and the visibility at once, keeping the tab", async () => {
		vi.useFakeTimers();
		try {
			const onquery = vi.fn();
			render(DecksBrowse, props({ decks: [OWN], total: 1, onquery }));

			await fireEvent.click(screen.getByRole("tab", { name: /Friends/ }));
			await fireEvent.input(screen.getByPlaceholderText("Search decks"), {
				target: { value: "second" }
			});
			expect(onquery).toHaveBeenCalledTimes(1);
			vi.advanceTimersByTime(400);
			expect(onquery).toHaveBeenLastCalledWith({
				scope: "friends",
				query: "second",
				visibility: undefined,
				limit: 50,
				offset: 0
			});

			await fireEvent.change(screen.getByLabelText("Visibility"), {
				target: { value: "public" }
			});
			expect(onquery).toHaveBeenLastCalledWith({
				scope: "friends",
				query: "second",
				visibility: "public",
				limit: 50,
				offset: 0
			});
		} finally {
			vi.useRealTimers();
		}
	});

	it("clears the filters from the no-match panel", async () => {
		const onquery = vi.fn();
		render(DecksBrowse, props({ decks: [], total: 0, onquery }));

		await fireEvent.change(screen.getByLabelText("Visibility"), { target: { value: "public" } });
		expect(screen.getByText("No decks match these filters.")).toBeInTheDocument();

		await fireEvent.click(screen.getByRole("button", { name: "Clear filters" }));
		expect(onquery).toHaveBeenLastCalledWith({
			scope: "own",
			query: "",
			visibility: undefined,
			limit: 50,
			offset: 0
		});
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

	it("hides the pager when one page holds every deck", () => {
		render(DecksBrowse, props({ decks: [OWN], total: 50 }));

		expect(screen.queryByRole("navigation", { name: "Deck pages" })).not.toBeInTheDocument();
	});

	it("pages forward and back with the filters kept", async () => {
		const onquery = vi.fn();
		const { rerender } = render(
			DecksBrowse,
			props({ decks: [OWN], total: 120, offset: 0, onquery })
		);
		const pager = within(screen.getByRole("navigation", { name: "Deck pages" }));

		expect(pager.getByText("Page 1 of 3")).toBeInTheDocument();
		expect(pager.getByRole("button", { name: "Previous" })).toBeDisabled();

		await fireEvent.click(screen.getByRole("tab", { name: /Public/ }));
		await fireEvent.click(pager.getByRole("button", { name: "Next" }));
		expect(onquery).toHaveBeenLastCalledWith({
			scope: "public",
			query: "",
			visibility: undefined,
			limit: 50,
			offset: 50
		});

		await rerender(props({ decks: [OWN], total: 120, offset: 100, onquery }));
		expect(pager.getByText("Page 3 of 3")).toBeInTheDocument();
		expect(pager.getByRole("button", { name: "Next" })).toBeDisabled();
		await fireEvent.click(pager.getByRole("button", { name: "Previous" }));
		expect(onquery).toHaveBeenLastCalledWith({
			scope: "public",
			query: "",
			visibility: undefined,
			limit: 50,
			offset: 50
		});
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
