// The deck card grid: card faces per face row, the "N per colour" stepper,
// the granular view grouped by colour, and the hover count that ticks up at
// 12 fps to the card's count.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, within } from "@testing-library/svelte";
import DeckColourGrid from "$components/decks/DeckColourGrid.svelte";

const KINDS = ["uni:red_1", "uni:blue_1", "uni:red_draw2", "uni:blue_draw2", "uni:wild"];
const CARDS = {
	"uni:red_1": 2,
	"uni:blue_1": 2,
	"uni:red_draw2": 2,
	"uni:blue_draw2": 1,
	"uni:wild": 4
};

function renderGrid(onchange = vi.fn(), cards: Record<string, number> = CARDS) {
	render(DeckColourGrid, { kinds: KINDS, cards, onchange });
	return onchange;
}

describe("DeckColourGrid", () => {
	beforeEach(() => vi.useFakeTimers());
	afterEach(() => vi.useRealTimers());

	it("shows one row per face with card faces and the per-colour count", () => {
		renderGrid();
		expect(screen.getByRole("radio", { name: "Per colour" })).toHaveAttribute(
			"aria-checked",
			"true"
		);
		expect(screen.getByLabelText("Count of 1 per colour")).toHaveValue(2);
		expect(screen.getByText("2 per colour")).toBeInTheDocument();
		expect(screen.getByText("Colours differ")).toBeInTheDocument();
		expect(screen.getByText("4 in total")).toBeInTheDocument();
		const ones = document.querySelector('[data-face="1"]') as HTMLElement;
		expect(ones.querySelectorAll(".skin-face")).toHaveLength(2);
	});

	it("steps every colour of a face at once", async () => {
		const onchange = renderGrid();
		await fireEvent.click(screen.getByRole("button", { name: "One more 1 per colour" }));
		expect(onchange).toHaveBeenCalledWith({ ...CARDS, "uni:red_1": 3, "uni:blue_1": 3 });
	});

	it("aligns a mixed row from its highest colour", async () => {
		const onchange = renderGrid();
		await fireEvent.click(screen.getByRole("button", { name: "One more Draw Two per colour" }));
		expect(onchange).toHaveBeenCalledWith({
			...CARDS,
			"uni:red_draw2": 3,
			"uni:blue_draw2": 3
		});
	});

	it("groups the granular view by colour with one count per card", async () => {
		const onchange = renderGrid();
		await fireEvent.click(screen.getByRole("radio", { name: "Each card" }));
		const red = document.querySelector('[data-group="red"]') as HTMLElement;
		expect(within(red).getByText("Red")).toBeInTheDocument();
		expect(within(red).getByText("4 cards")).toBeInTheDocument();
		await fireEvent.click(screen.getByRole("button", { name: "One more uni:blue_draw2" }));
		expect(onchange).toHaveBeenCalledWith({ ...CARDS, "uni:blue_draw2": 2 });
	});

	it("counts up to the card count while a card is hovered", async () => {
		renderGrid();
		const fan = document.querySelector('[data-face="jolly"] .deck-card-hover') as HTMLElement;
		await fireEvent.pointerEnter(fan);
		expect(fan).toHaveClass("deck-card-lifted");
		const badge = within(fan).getByTestId("deck-count-badge");
		expect(badge).toHaveTextContent("×0");
		await vi.advanceTimersByTimeAsync(1000 / 12);
		expect(badge.textContent).not.toBe("×0");
		await vi.advanceTimersByTimeAsync(1000);
		expect(within(fan).getByTestId("deck-count-badge")).toHaveTextContent("×4");
		await fireEvent.pointerLeave(fan);
		expect(fan).not.toHaveClass("deck-card-lifted");
	});

	it("clears the hover count interval on unmount", async () => {
		const clear = vi.spyOn(globalThis, "clearInterval");
		const { unmount } = render(DeckColourGrid, { kinds: KINDS, cards: CARDS, onchange: vi.fn() });
		const fan = document.querySelector('[data-face="jolly"] .deck-card-hover') as HTMLElement;
		await fireEvent.pointerEnter(fan);
		expect(vi.getTimerCount()).toBe(1);
		await unmount();
		expect(clear).toHaveBeenCalled();
		expect(vi.getTimerCount()).toBe(0);
		clear.mockRestore();
	});

	it("starts in the granular view when no kind has a known face", () => {
		render(DeckColourGrid, {
			kinds: ["bombs:bomb"],
			cards: { "bombs:bomb": 3 },
			onchange: vi.fn()
		});
		expect(screen.getByRole("radio", { name: "Each card" })).toHaveAttribute(
			"aria-checked",
			"true"
		);
		expect(screen.getByLabelText("Count of bombs:bomb")).toHaveValue(3);
	});
});
