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

function deferred<T>() {
	let resolve!: (value: T) => void;
	const promise = new Promise<T>((done) => {
		resolve = done;
	});
	return { promise, resolve };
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

	it("empties the previous tab's rows while the new tab is pending", async () => {
		const friendsPage = deferred<Response>();
		const friendsDeck: DeckRow = { ...DECK, deck_id: 2, name: "Friend Deck" };
		vi.mocked(fetch).mockImplementation((input) => {
			if (String(input).includes("scope=friends")) return friendsPage.promise;
			return Promise.resolve(jsonResponse({ decks: [DECK], total: 60 }));
		});
		render(DecksScreen);
		await screen.findByText("Chaos Classic");
		await waitFor(() => expect(screen.getByRole("tab", { name: /Own/ })).toHaveTextContent("60"));

		await fireEvent.click(screen.getByRole("tab", { name: /Friends/ }));

		await waitFor(() => expect(screen.queryByText("Chaos Classic")).not.toBeInTheDocument());
		expect(screen.getByText("Loading decks…")).toBeInTheDocument();
		expect(screen.getByRole("tab", { name: /Friends/ })).not.toHaveTextContent("60");

		friendsPage.resolve(jsonResponse({ decks: [friendsDeck], total: 1 }));

		await screen.findByText("Friend Deck");
		expect(screen.queryByText("Chaos Classic")).not.toBeInTheDocument();
		await waitFor(() =>
			expect(screen.getByRole("tab", { name: /Friends/ })).toHaveTextContent("1")
		);
	});

	it("stops stepping back when the count and the page disagree", async () => {
		let pageTwoCalls = 0;
		vi.mocked(fetch).mockImplementation((input) => {
			if (!String(input).includes("offset=50")) {
				return Promise.resolve(jsonResponse({ decks: [DECK], total: 120 }));
			}
			pageTwoCalls++;
			// WARN: the cap keeps a regression from looping the test forever.
			const rows = pageTwoCalls > 20 ? [DECK] : [];
			return Promise.resolve(jsonResponse({ decks: rows, total: 51 }));
		});
		render(DecksScreen);
		await waitFor(() => expect(screen.getByRole("button", { name: "Next" })).toBeEnabled());

		await fireEvent.click(screen.getByRole("button", { name: "Next" }));
		await waitFor(() => expect(pageTwoCalls).toBeGreaterThan(0));
		await new Promise((resolve) => setTimeout(resolve, 50));

		expect(pageTwoCalls).toBeLessThanOrEqual(2);
	});

	it("keeps the newer tab when an older page answers empty afterwards", async () => {
		const olderPage = deferred<Response>();
		vi.mocked(fetch).mockImplementation((input) => {
			const url = String(input);
			if (url.includes("scope=own") && url.includes("offset=50")) return olderPage.promise;
			return Promise.resolve(jsonResponse({ decks: [DECK], total: 120 }));
		});
		render(DecksScreen);
		await waitFor(() => expect(screen.getByRole("button", { name: "Next" })).toBeEnabled());
		await fireEvent.click(screen.getByRole("button", { name: "Next" }));
		await fireEvent.click(screen.getByRole("tab", { name: /Friends/ }));
		await waitFor(() => expect(lastUrl()).toBe("/decks?scope=friends&limit=50&offset=0"));
		const callsBefore = vi.mocked(fetch).mock.calls.length;

		olderPage.resolve(jsonResponse({ decks: [], total: 120 }));
		await new Promise((resolve) => setTimeout(resolve, 50));

		expect(vi.mocked(fetch).mock.calls.length).toBe(callsBefore);
		expect(lastUrl()).toBe("/decks?scope=friends&limit=50&offset=0");
	});

	it("pages by the screen's size when the store still holds its default", async () => {
		vi.mocked(fetch).mockImplementationOnce(() =>
			Promise.resolve(new Response("{}", { status: 500 }))
		);
		render(DecksScreen);
		await waitFor(() => expect(storeDecks.status).toBe("error"));

		await fireEvent.click(screen.getByRole("tab", { name: /Friends/ }));

		await waitFor(() => expect(lastUrl()).toBe("/decks?scope=friends&limit=50&offset=0"));
	});
});
