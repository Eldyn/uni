// The unlock dialog: the server's slot number and price, the balance after,
// and the states for an unlock route that is not there yet.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor } from "@testing-library/svelte";
import DeckUnlockDialog from "$components/decks/DeckUnlockDialog.svelte";
import type { DeckSlots } from "$stores/decksStore.svelte";

const store = vi.hoisted(() => ({ unlockSlot: vi.fn() }));

vi.mock("$stores/decksStore.svelte", () => ({
	storeDecks: store,
	newDeckRequestId: () => "req-1"
}));

const SLOTS: DeckSlots = {
	used: 3,
	available: 0,
	slots: 3,
	max_slots: 5,
	next_price: 100,
	card_limit: 1024
};

function props(overrides: Record<string, unknown> = {}) {
	return {
		open: true,
		slots: SLOTS,
		balance: 250,
		onunlocked: () => {},
		...overrides
	};
}

describe("DeckUnlockDialog", () => {
	beforeEach(() => {
		vi.resetAllMocks();
	});

	it("shows the next slot, the server price and the balance after", () => {
		render(DeckUnlockDialog, props());

		expect(screen.getByRole("heading", { name: "Unlock slot 4" })).toBeInTheDocument();
		expect(
			screen.getByText("Slot 4 costs 100 Blanks. The unlock is permanent.")
		).toBeInTheDocument();
		expect(screen.getByText("Balance")).toBeInTheDocument();
		expect(screen.getByText("250")).toBeInTheDocument();
		expect(screen.getByText("Balance after")).toBeInTheDocument();
		expect(screen.getByText("150")).toBeInTheDocument();
		expect(screen.getByRole("button", { name: "Unlock for 100 Blanks" })).toBeInTheDocument();
	});

	it("confirms the purchase once and reports the unlock", async () => {
		const onunlocked = vi.fn();
		store.unlockSlot.mockResolvedValue({
			ok: true,
			data: {
				used: 3,
				available: 1,
				slots: 4,
				max_slots: 5,
				next_price: 200,
				card_limit: 1024
			}
		});
		render(DeckUnlockDialog, props({ onunlocked }));

		await fireEvent.click(screen.getByRole("button", { name: "Unlock for 100 Blanks" }));

		await waitFor(() => expect(onunlocked).toHaveBeenCalledTimes(1));
		expect(store.unlockSlot).toHaveBeenCalledWith("req-1");
	});

	it("says the unlock route is not there yet and hides the purchase", async () => {
		store.unlockSlot.mockResolvedValue({
			ok: false,
			code: "not_found",
			detail: "",
			status: 404
		});
		render(DeckUnlockDialog, props());

		await fireEvent.click(screen.getByRole("button", { name: "Unlock for 100 Blanks" }));

		await waitFor(() =>
			expect(
				screen.getByText("Slot unlocks are not available yet. Nothing was charged.")
			).toBeInTheDocument()
		);
		expect(screen.queryByRole("button", { name: /Unlock for/ })).not.toBeInTheDocument();
	});

	it("explains a refused payment with the server price and the balance", async () => {
		store.unlockSlot.mockResolvedValue({
			ok: false,
			code: "insufficient_cash",
			detail: "",
			status: 402
		});
		render(DeckUnlockDialog, props({ balance: 40 }));

		await fireEvent.click(screen.getByRole("button", { name: "Unlock for 100 Blanks" }));

		await waitFor(() =>
			expect(screen.getByText("You need 100 Blanks. Your balance is 40.")).toBeInTheDocument()
		);
	});

	it("shows the server's retry delay after a 429", async () => {
		store.unlockSlot.mockResolvedValue({
			ok: false,
			code: "rate_limited",
			detail: "",
			status: 429,
			retry_after_s: 30
		});
		render(DeckUnlockDialog, props());

		await fireEvent.click(screen.getByRole("button", { name: "Unlock for 100 Blanks" }));

		await waitFor(() =>
			expect(screen.getByText("Too many attempts. Try again in 30 seconds.")).toBeInTheDocument()
		);
	});

	it("does not invent a balance before the economy answers", () => {
		render(DeckUnlockDialog, props({ balance: null }));

		expect(screen.queryByText("Balance")).not.toBeInTheDocument();
		expect(screen.queryByText("Balance after")).not.toBeInTheDocument();
		expect(screen.getByRole("button", { name: "Unlock for 100 Blanks" })).toBeInTheDocument();
	});
});
