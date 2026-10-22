// One square customisation tile: the rarity background, the art, the selected
// outline and the Blanks icon that marks an unowned item. The tile carries no
// text labels at all.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, render, screen } from "@testing-library/svelte";
import ItemTile from "$components/customisation/ItemTile.svelte";
import tileSource from "../../components/customisation/ItemTile.svelte?raw";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import { rarityTileBackground } from "$lib/shop/rarity";
import type { CatalogueItem, Loadout, Rarity } from "$lib/avatar/types";
import { avatarFixture } from "$lib/__tests__/avatar/avatarFixture";

vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({
		get url() {
			return "blob:tile";
		},
		set: vi.fn(),
		destroy: vi.fn()
	})
}));

const viewer: Loadout = { shape: "uni:round", skin: "basic:green", slots: {} };

function makeItem(overrides: Partial<CatalogueItem> = {}): CatalogueItem {
	return {
		id: "uni:eyes_wide",
		slot: "eyes",
		name: "Wide eyes",
		asset: { kind: "strip", path: "eyes/uni_eyes_wide.png" },
		regions: 1,
		rarity: "common",
		price: 50,
		...overrides
	};
}

function renderTile(item: CatalogueItem, props: Record<string, unknown> = {}) {
	const onselect = vi.fn();
	const utils = render(ItemTile, {
		props: { item, owned: false, loadout: viewer, onselect, ...props }
	});
	return { onselect, ...utils };
}

/** The declarations of one CSS rule, read straight from the component source. */
function cssBlock(source: string, selector: string): string {
	const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
	const match = source.match(new RegExp(`${escaped}\\s*\\{([^}]*)\\}`));
	if (!match) throw new Error(`rule not found: ${selector}`);
	return match[1];
}

beforeEach(() => {
	setCatalogueForTest(avatarFixture());
});

afterEach(cleanup);

describe("ItemTile rarity backgrounds", () => {
	for (const rarity of ["common", "rare", "epic"] as Rarity[]) {
		it(`darkens the ${rarity} rarity colour for the tile background`, () => {
			const { container } = renderTile(makeItem({ rarity }));
			const tile = container.querySelector<HTMLElement>(".item-tile");

			expect(tile?.dataset.rarity).toBe(rarity);
			expect(tile?.style.getPropertyValue("--tile-bg")).toBe(rarityTileBackground(rarity));
		});
	}

	it("keeps every tile background at the same readable luminance", () => {
		const backgrounds = new Set(
			(["common", "rare", "epic"] as Rarity[]).map((rarity) => rarityTileBackground(rarity))
		);
		expect(backgrounds.size).toBe(3);
	});

	it("paints the art square with the darkened rarity colour", () => {
		const art = cssBlock(tileSource, ".item-tile-art");
		expect(art).toMatch(/aspect-ratio:\s*1/);
		expect(art).toMatch(/background:\s*var\(--tile-bg\)/);
	});
});

describe("ItemTile labels", () => {
	it("shows only the Blanks icon on an unowned item", () => {
		const { container } = renderTile(makeItem());

		expect(screen.getByRole("img", { name: "Blank" })).toBeInTheDocument();
		expect(container.querySelector(".item-tile-blanks .blank-icon")).toBeTruthy();
		expect(container.textContent?.trim()).toBe("");
		expect(screen.queryByText("Wide eyes")).toBeNull();
		expect(screen.queryByText("50")).toBeNull();
		expect(screen.queryByText("OWNED")).toBeNull();
	});

	it("shows neither the Blanks icon nor any text on an owned item", () => {
		const { container } = renderTile(makeItem(), { owned: true });

		expect(screen.queryByRole("img", { name: "Blank" })).toBeNull();
		expect(container.querySelector(".item-tile-blanks")).toBeNull();
		expect(container.textContent?.trim()).toBe("");
		expect(screen.queryByText("Wide eyes")).toBeNull();
		expect(screen.queryByText("OWNED")).toBeNull();
	});

	it("pins the Blanks icon to the bottom-left corner", () => {
		const style = cssBlock(tileSource, ".item-tile-blanks");
		expect(style).toMatch(/position:\s*absolute/);
		expect(style).toMatch(/left:/);
		expect(style).toMatch(/bottom:/);
	});

	it("marks owned and locked tiles distinctly", () => {
		const locked = renderTile(makeItem());
		expect(locked.container.querySelector(".item-tile")?.getAttribute("data-state")).toBe("locked");
		cleanup();

		const owned = renderTile(makeItem(), { owned: true });
		expect(owned.container.querySelector(".item-tile")?.getAttribute("data-state")).toBe("owned");
	});
});

describe("ItemTile selection", () => {
	it("marks the selected tile with the accent outline and a tab stop", () => {
		const { container } = renderTile(makeItem(), { selected: true });
		const tile = container.querySelector<HTMLElement>(".item-tile");

		expect(tile?.dataset.selected).toBe("true");
		expect(tile?.querySelector(".item-tile-open")?.getAttribute("tabindex")).toBe("0");
		expect(cssBlock(tileSource, '.item-tile[data-selected="true"]')).toMatch(
			/outline:\s*3px solid var\(--accent\)/
		);
	});

	it("leaves an unselected tile out of the tab order", () => {
		const { container } = renderTile(makeItem());
		expect(container.querySelector(".item-tile-open")?.getAttribute("tabindex")).toBe("-1");
	});
});
