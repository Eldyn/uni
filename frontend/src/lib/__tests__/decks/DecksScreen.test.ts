// The Decks screen hands the browse list its state: the tab chooses the server
// scope, the badge counts with that scope and paging keeps it.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor } from "@testing-library/svelte";
import DecksScreen from "$components/decks/DecksScreen.svelte";
import { storeDecks, type DeckRow } from "$stores/decksStore.svelte";

global.fetch = vi.fn();

const DECK: DeckRow = {
	deck_id: 1,
	name: "Chaos Classic",
	description: "Seven-zero stack.",
	visibility: "friends",
	base_deck: "uni:classic",
	mods: ["uni", "seven_zero"],
	overrides: { cards: {}, settings: {} },
	copy_of: null,
	shared: false,
	owned: false,
	owner: "amico",
	availability: { ok: true, missing_mods: [] },
	created_s: 1_760_000_000,
	updated_s: 1_760_000_100
};

function jsonResponse(body: unknown): Response {
	return new Response(JSON.stringify(body), { status: 200 });
}

function lastUrl(): string {
	const call = vi.mocked(fetch).mock.calls.at(-1);
	if (!call) throw new Error("fetch was not called");
	return String(call[0]);
}

describe("DecksScreen", () => {
	beforeEach(() => {
		vi.resetAllMocks();
		storeDecks.reset();
		vi.mocked(fetch).mockImplementation(() =>
			Promise.resolve(jsonResponse({ decks: [DECK], total: 60 }))
		);
	});

	it("picks the open tab's scope in the query and keeps it through the pager", async () => {
		render(DecksScreen);

		await waitFor(() => expect(lastUrl()).toBe("/decks?scope=own&limit=50&offset=0"));
		await waitFor(() => expect(screen.getByRole("tab", { name: /Own/ })).toHaveTextContent("60"));

		await fireEvent.click(screen.getByRole("tab", { name: /Friends/ }));
		await waitFor(() => expect(lastUrl()).toBe("/decks?scope=friends&limit=50&offset=0"));
		expect(screen.getByRole("tab", { name: /Friends/ })).toHaveAttribute("aria-selected", "true");
		await waitFor(() => expect(screen.getByRole("button", { name: "Next" })).toBeEnabled());

		await fireEvent.click(screen.getByRole("button", { name: "Next" }));
		await waitFor(() => expect(lastUrl()).toBe("/decks?scope=friends&limit=50&offset=50"));
		await waitFor(() => expect(screen.getByText("Page 2 of 2")).toBeInTheDocument());
	});
});
