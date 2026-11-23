// The shop home type tiles: one pixel-cornered button per shop type, glyph and
// label in the type colour. Pressing a tile reports its type.

import { afterEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/svelte";
import TypeTiles from "$components/shop/TypeTiles.svelte";
import typeTilesSource from "../../components/shop/TypeTiles.svelte?raw";
import { SHOP_TYPES } from "$lib/shop/itemTypes";

afterEach(cleanup);

describe("TypeTiles", () => {
	it("renders one labelled button per type", () => {
		render(TypeTiles, { props: { types: [...SHOP_TYPES], onselect: vi.fn() } });

		const buttons = screen.getAllByRole("button");
		expect(buttons).toHaveLength(SHOP_TYPES.length);
		expect(buttons.map((button) => button.textContent?.trim())).toEqual([
			"Avatar",
			"Cards",
			"Board",
			"Background",
			"Rules"
		]);
	});

	it("draws the border along the notched corners", () => {
		render(TypeTiles, { props: { types: [...SHOP_TYPES], onselect: vi.fn() } });

		const buttons = screen.getAllByRole("button");
		expect(buttons.map((button) => button.getAttribute("data-type"))).toEqual([...SHOP_TYPES]);
		for (const button of buttons) {
			expect(button).toHaveClass("pixel-bordered");
			expect(button).not.toHaveClass("pixel-corners");
		}

		const css = typeTilesSource.slice(typeTilesSource.indexOf("<style>"));
		const rule = css.match(/\.type-tile\s*\{([^}]*)\}/)![1];
		expect(rule).toMatch(/--pc-border:\s*var\(--type-colour\)/);
		expect(rule).toMatch(/--pc-fill:\s*color-mix/);
		expect(rule).not.toMatch(/border:\s*2px solid/);
		expect(rule).not.toMatch(/background:/);
		expect(css).toMatch(/\.type-tile:hover\s*\{[^}]*--pc-fill:\s*color-mix/);
	});

	it("draws the type glyph hidden from assistive tech", () => {
		const { container } = render(TypeTiles, {
			props: { types: ["board"], onselect: vi.fn() }
		});

		const glyph = container.querySelector(".pixelart-icons-font-grid-2x2-2");
		expect(glyph?.getAttribute("aria-hidden")).toBe("true");
	});

	it("names the tile group", () => {
		render(TypeTiles, { props: { types: [...SHOP_TYPES], onselect: vi.fn() } });

		expect(screen.getByRole("group", { name: "Browse by type" })).toBeTruthy();
	});

	it("reports the pressed type", async () => {
		const onselect = vi.fn();
		render(TypeTiles, { props: { types: [...SHOP_TYPES], onselect } });

		await fireEvent.click(screen.getByRole("button", { name: "Cards" }));
		expect(onselect).toHaveBeenCalledExactlyOnceWith("cards");
	});
});
