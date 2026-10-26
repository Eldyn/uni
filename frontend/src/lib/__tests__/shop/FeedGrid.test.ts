// A titled shop feed grid: one card per entry drawn by the caller's snippet,
// a single tabbable card with arrow-key focus, and an empty-state line.

import { afterEach, describe, expect, it } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/svelte";
import ProbeCards from "./ProbeCards.svelte";
import feedGridSource from "../../components/shop/FeedGrid.svelte?raw";

afterEach(cleanup);

type Entry = { id: string };

function entries(count: number): Entry[] {
	return Array.from({ length: count }, (_, index) => ({ id: `uni:item_${index}` }));
}

function renderGrid(items: Entry[]) {
	return render(ProbeCards, {
		props: { view: "grid", title: "On sale", items, empty: "Nothing here yet." }
	});
}

function cards(container: HTMLElement): HTMLElement[] {
	return [...container.querySelectorAll<HTMLElement>("[data-item-id]")];
}

describe("FeedGrid", () => {
	it("titles the grid and draws one card per entry in order", () => {
		const { container } = renderGrid(entries(3));

		const heading = screen.getByRole("heading", { level: 2, name: "On sale" });
		expect(heading).toBeInTheDocument();
		expect(screen.getByRole("list", { name: "On sale" })).toBeInTheDocument();
		expect(cards(container).map((card) => card.dataset.itemId)).toEqual([
			"uni:item_0",
			"uni:item_1",
			"uni:item_2"
		]);
	});

	it("shows the empty text and no list when there are no entries", () => {
		renderGrid([]);

		expect(screen.getByText("Nothing here yet.")).toBeInTheDocument();
		expect(screen.queryByRole("list")).toBeNull();
	});

	it("makes exactly one card tabbable, the first by default", () => {
		const { container } = renderGrid(entries(3));

		expect(cards(container).map((card) => card.tabIndex)).toEqual([0, -1, -1]);
	});

	it("moves focus and the tab stop with the arrow, Home and End keys", async () => {
		const { container } = renderGrid(entries(4));
		const list = cards(container);
		list[0].focus();

		await fireEvent.keyDown(list[0], { key: "ArrowRight" });
		expect(document.activeElement).toBe(list[1]);
		expect(cards(container).map((card) => card.tabIndex)).toEqual([-1, 0, -1, -1]);

		await fireEvent.keyDown(list[1], { key: "End" });
		expect(document.activeElement).toBe(list[3]);

		await fireEvent.keyDown(list[3], { key: "ArrowRight" });
		expect(document.activeElement).toBe(list[3]);

		await fireEvent.keyDown(list[3], { key: "Home" });
		expect(document.activeElement).toBe(list[0]);

		await fireEvent.keyDown(list[0], { key: "ArrowLeft" });
		expect(document.activeElement).toBe(list[0]);
	});

	it("puts the tab stop back on the first card when the entries change", async () => {
		const { container, rerender } = renderGrid(entries(4));
		const list = cards(container);
		list[0].focus();
		await fireEvent.keyDown(list[0], { key: "End" });
		expect(cards(container).map((card) => card.tabIndex)).toEqual([-1, -1, -1, 0]);

		await rerender({ items: entries(3) });

		expect(cards(container).map((card) => card.tabIndex)).toEqual([0, -1, -1]);
	});

	it("puts the tab stop back on the first card when the title changes", async () => {
		const { container, rerender } = renderGrid(entries(3));
		const list = cards(container);
		list[0].focus();
		await fireEvent.keyDown(list[0], { key: "End" });

		await rerender({ title: "Cheapest" });

		expect(cards(container).map((card) => card.tabIndex)).toEqual([0, -1, -1]);
	});

	it("lets the title take focus from a script but not from Tab", () => {
		renderGrid(entries(1));

		expect(screen.getByRole("heading", { level: 2, name: "On sale" })).toHaveAttribute(
			"tabindex",
			"-1"
		);
	});

	it("lays the cards out in an auto-fill grid of at least 140px", () => {
		// jsdom has no layout, so the rule is pinned in the component source.
		expect(feedGridSource).toMatch(
			/grid-template-columns:\s*repeat\(auto-fill,\s*minmax\(140px,\s*1fr\)\)/
		);
	});
});
