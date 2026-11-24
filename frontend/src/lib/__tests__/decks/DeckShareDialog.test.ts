// The share dialog: mint or show the code, copy the code and the link, and
// revoke it. The text says a code grants view and copy, not lobby use.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor } from "@testing-library/svelte";
import DeckShareDialog from "$components/decks/DeckShareDialog.svelte";

const store = vi.hoisted(() => ({
	mintShareCode: vi.fn(),
	revokeShareCode: vi.fn()
}));

vi.mock("$stores/decksStore.svelte", () => ({
	storeDecks: store,
	newDeckRequestId: () => "req-1"
}));

const noop = () => {};

const writeText = vi.fn();

function props(overrides: Record<string, unknown> = {}) {
	return {
		open: true,
		deckId: 1,
		deckName: "Chaos Classic",
		shared: false,
		onchanged: noop,
		...overrides
	};
}

describe("DeckShareDialog", () => {
	beforeEach(() => {
		vi.resetAllMocks();
		Object.defineProperty(navigator, "clipboard", {
			value: { writeText },
			configurable: true
		});
	});

	it("explains the code and mints one on request", async () => {
		store.mintShareCode.mockResolvedValue({
			ok: true,
			data: { deck_id: 1, share_code: "ABCD2345", shared: true }
		});
		const onchanged = vi.fn();
		render(DeckShareDialog, props({ onchanged }));

		expect(screen.getByText(/view and copy this deck/)).toBeInTheDocument();
		expect(screen.getByText(/does not let them use it in a lobby/)).toBeInTheDocument();

		await fireEvent.click(screen.getByRole("button", { name: "Create share code" }));

		await waitFor(() => expect(screen.getByText("ABCD2345")).toBeInTheDocument());
		expect(store.mintShareCode).toHaveBeenCalledWith(1);
		expect(onchanged).toHaveBeenCalledTimes(1);
		expect(screen.getByLabelText("Share link")).toHaveValue(
			`${window.location.origin}/decks?code=ABCD2345`
		);
	});

	it("shows the existing code without a second click", async () => {
		store.mintShareCode.mockResolvedValue({
			ok: true,
			data: { deck_id: 1, share_code: "ABCD2345", shared: true }
		});
		render(DeckShareDialog, props({ shared: true }));

		await waitFor(() => expect(screen.getByText("ABCD2345")).toBeInTheDocument());
		expect(store.mintShareCode).toHaveBeenCalledWith(1);
	});

	it("copies the code and the link", async () => {
		store.mintShareCode.mockResolvedValue({
			ok: true,
			data: { deck_id: 1, share_code: "ABCD2345", shared: true }
		});
		writeText.mockResolvedValue(undefined);
		render(DeckShareDialog, props({ shared: true }));
		await waitFor(() => expect(screen.getByText("ABCD2345")).toBeInTheDocument());

		await fireEvent.click(screen.getByRole("button", { name: "Copy code" }));
		await waitFor(() => expect(writeText).toHaveBeenCalledWith("ABCD2345"));
		expect(screen.getByText("Copied.")).toBeInTheDocument();

		await fireEvent.click(screen.getByRole("button", { name: "Copy link" }));
		await waitFor(() =>
			expect(writeText).toHaveBeenCalledWith(`${window.location.origin}/decks?code=ABCD2345`)
		);
	});

	it("says how to copy by hand when the clipboard is unavailable", async () => {
		store.mintShareCode.mockResolvedValue({
			ok: true,
			data: { deck_id: 1, share_code: "ABCD2345", shared: true }
		});
		writeText.mockRejectedValue(new Error("denied"));
		render(DeckShareDialog, props({ shared: true }));
		await waitFor(() => expect(screen.getByText("ABCD2345")).toBeInTheDocument());

		await fireEvent.click(screen.getByRole("button", { name: "Copy code" }));

		await waitFor(() =>
			expect(screen.getByText(/Select the code and copy it by hand/)).toBeInTheDocument()
		);
	});

	it("revokes the code and says it no longer opens the deck", async () => {
		store.mintShareCode.mockResolvedValue({
			ok: true,
			data: { deck_id: 1, share_code: "ABCD2345", shared: true }
		});
		store.revokeShareCode.mockResolvedValue({
			ok: true,
			data: { deck_id: 1, shared: false }
		});
		const onchanged = vi.fn();
		render(DeckShareDialog, props({ shared: true, onchanged }));
		await waitFor(() => expect(screen.getByText("ABCD2345")).toBeInTheDocument());

		await fireEvent.click(screen.getByRole("button", { name: "Revoke code" }));

		await waitFor(() => expect(screen.getByText(/The code is revoked/)).toBeInTheDocument());
		expect(store.revokeShareCode).toHaveBeenCalledWith(1);
		expect(screen.queryByText("ABCD2345")).not.toBeInTheDocument();
		expect(screen.getByRole("button", { name: "Create share code" })).toBeInTheDocument();
	});

	it("says sharing is not available when the route is missing", async () => {
		store.mintShareCode.mockResolvedValue({
			ok: false,
			code: "unavailable",
			detail: "",
			status: 501
		});
		render(DeckShareDialog, props());

		await fireEvent.click(screen.getByRole("button", { name: "Create share code" }));

		await waitFor(() =>
			expect(screen.getByText("Sharing is not available yet.")).toBeInTheDocument()
		);
	});
});
