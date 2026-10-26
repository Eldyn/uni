import { describe, it, expect, vi } from "vitest";
import { render, screen, fireEvent } from "@testing-library/svelte";
import { tick } from "svelte";

import TileGrid, { type GridTile } from "$components/shell/TileGrid.svelte";

const GRID_LABEL = "Section menu";

const TILES: GridTile[] = [
	{ id: "alpha", label: "Alpha", icon: "pixelart-icons-font-home" },
	{ id: "beta", label: "Beta", icon: "pixelart-icons-font-shirt" },
	{ id: "gamma", label: "Gamma", icon: "pixelart-icons-font-trophy" },
	{ id: "delta", label: "Delta", icon: "pixelart-icons-font-heart" }
];

const tile = (name: string) => screen.getByRole("menuitem", { name });

function renderGrid(tiles: GridTile[] = TILES) {
	const onSelect = vi.fn<(id: string) => void>();
	render(TileGrid, { tiles, ariaLabel: GRID_LABEL, onSelect });
	return { onSelect };
}

describe("TileGrid", () => {
	it("renders a labelled menu with one menuitem per tile", () => {
		renderGrid();

		expect(screen.getByRole("menu", { name: GRID_LABEL })).toBeInTheDocument();
		expect(screen.getAllByRole("menuitem")).toHaveLength(TILES.length);
	});

	it("focuses the first enabled tile on mount", async () => {
		renderGrid([{ ...TILES[0], disabled: true }, ...TILES.slice(1)]);
		await tick();

		expect(tile("Beta")).toHaveFocus();
	});

	it("arrow right and left wrap across enabled tiles, skipping disabled ones", async () => {
		renderGrid([TILES[0], { ...TILES[1], disabled: true }, TILES[2], TILES[3]]);
		await tick();

		await fireEvent.keyDown(tile("Alpha"), { key: "ArrowRight" });
		expect(tile("Gamma")).toHaveFocus();

		await fireEvent.keyDown(tile("Gamma"), { key: "ArrowRight" });
		expect(tile("Delta")).toHaveFocus();

		await fireEvent.keyDown(tile("Delta"), { key: "ArrowRight" });
		expect(tile("Alpha")).toHaveFocus();

		await fireEvent.keyDown(tile("Alpha"), { key: "ArrowLeft" });
		expect(tile("Delta")).toHaveFocus();
	});

	it("arrow down moves one row of 3 and stays put past the end", async () => {
		renderGrid();
		await tick();

		await fireEvent.keyDown(tile("Alpha"), { key: "ArrowDown" });
		expect(tile("Delta")).toHaveFocus();

		await fireEvent.keyDown(tile("Delta"), { key: "ArrowDown" });
		expect(tile("Delta")).toHaveFocus();
	});

	it("enter on a tile selects its id", async () => {
		const { onSelect } = renderGrid();
		await tick();

		await fireEvent.keyDown(tile("Gamma"), { key: "Enter" });

		expect(onSelect).toHaveBeenCalledExactlyOnceWith("gamma");
	});

	it("clicking a disabled tile does not select it", async () => {
		const { onSelect } = renderGrid([{ ...TILES[0], disabled: true }, ...TILES.slice(1)]);

		await fireEvent.click(tile("Alpha"));

		expect(tile("Alpha")).toHaveAttribute("aria-disabled", "true");
		expect(onSelect).not.toHaveBeenCalled();
	});

	it("moves the tab stop to the first enabled tile when the focused one disappears", async () => {
		const onSelect = vi.fn<(id: string) => void>();
		const { rerender } = render(TileGrid, { tiles: TILES, ariaLabel: GRID_LABEL, onSelect });
		await tick();
		await fireEvent.keyDown(tile("Alpha"), { key: "ArrowDown" });
		expect(tile("Delta")).toHaveAttribute("tabindex", "0");

		await rerender({ tiles: TILES.slice(0, 3) });

		expect(tile("Alpha")).toHaveAttribute("tabindex", "0");
	});

	it("marks only the active tile with aria-current", () => {
		renderGrid([TILES[0], { ...TILES[1], active: true }, TILES[2]]);

		expect(tile("Beta")).toHaveAttribute("aria-current", "true");
		expect(tile("Alpha")).not.toHaveAttribute("aria-current");
		expect(tile("Gamma")).not.toHaveAttribute("aria-current");
	});
});
