// One My Collection tile: the item art in a square (an avatar part on the
// isolated dummy, a table cosmetic or set as a poster), the name and the
// price or state below, and the equipped, selected, NEW and secret states.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/svelte";
import type { CatalogueItem } from "$lib/avatar/types";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import { avatarFixture, fullLoadout } from "$lib/__tests__/avatar/avatarFixture";
import type { TileIconMode } from "$lib/shop/itemView";

const baked = vi.hoisted(() => ({
	url: null as string | null,
	set: vi.fn(),
	destroy: vi.fn()
}));

vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({
		get url() {
			return baked.url;
		},
		set: baked.set,
		destroy: baked.destroy
	})
}));

vi.mock("$lib/avatar/artBoundsLoader", () => ({
	loadItemArtBounds: () => Promise.resolve(null)
}));

import CollectionTile from "$components/collection/CollectionTile.svelte";
import ItemStage from "$components/shop/ItemStage.svelte";
import tileSource from "../../components/collection/CollectionTile.svelte?raw";

const NOW = Date.parse("2026-10-26T12:00:00Z");
const DAY_MS = 24 * 60 * 60 * 1000;

function isoAt(offsetMs: number): string {
	return new Date(NOW + offsetMs).toISOString();
}

function eyesItem(overrides: Partial<CatalogueItem> = {}): CatalogueItem {
	const item = avatarFixture().items.find((entry) => entry.id === "uni:eyes_wide");
	if (!item) throw new Error("missing fixture item uni:eyes_wide");
	return { ...item, ...overrides };
}

function cardFaceItem(overrides: Partial<CatalogueItem> = {}): CatalogueItem {
	return {
		id: "uni:face_neon",
		slot: "card_face",
		name: "Neon",
		asset: { kind: "still", path: "cards/faces/uni_face_neon" },
		regions: 0,
		rarity: "rare",
		price: 300,
		...overrides
	} as CatalogueItem;
}

function setItem(): CatalogueItem {
	const item = avatarFixture().items.find((entry) => entry.id === "uni:set_suit");
	if (!item) throw new Error("missing fixture item uni:set_suit");
	return item;
}

type TileProps = {
	owned?: boolean;
	equipped?: boolean;
	selected?: boolean;
	isNew?: boolean;
	iconMode?: TileIconMode;
	onselect?: () => void;
};

function renderTile(item: CatalogueItem, props: TileProps = {}) {
	return render(CollectionTile, {
		props: {
			item,
			viewer: fullLoadout(),
			owned: props.owned ?? true,
			equipped: props.equipped ?? false,
			selected: props.selected ?? false,
			isNew: props.isNew ?? false,
			iconMode: props.iconMode ?? "item",
			nowMs: NOW,
			onselect: props.onselect ?? vi.fn()
		}
	});
}

function tileButton(container: HTMLElement): HTMLButtonElement {
	return container.querySelector<HTMLButtonElement>("button.collection-tile")!;
}

beforeEach(() => {
	setCatalogueForTest(avatarFixture());
	baked.url = "blob:avatar";
	baked.set.mockClear();
	baked.destroy.mockClear();
});

afterEach(() => {
	cleanup();
});

describe("CollectionTile", () => {
	it("shows the name and no price for an owned item", () => {
		const { container } = renderTile(eyesItem(), { owned: true });
		const tile = tileButton(container);

		expect(tile.getAttribute("data-item-id")).toBe("uni:eyes_wide");
		expect(tile.getAttribute("data-state")).toBe("owned");
		expect(container.querySelector(".tile-name")).toHaveTextContent("Wide eyes");
		expect(container.querySelector(".tile-price")).toBeNull();
	});

	it("shows the price with the Blank icon for an unowned item", () => {
		const { container } = renderTile(eyesItem({ price: 50 }), { owned: false });

		expect(tileButton(container).getAttribute("data-state")).toBe("locked");
		const price = container.querySelector(".tile-price");
		expect(price).toHaveTextContent("50");
		expect(price?.querySelector(".blank-icon")).toBeTruthy();
	});

	it("strikes the old price and shows the percent off during a sale", () => {
		const item = eyesItem({
			price: 100,
			sale: { price: 60, from: isoAt(-DAY_MS), until: isoAt(DAY_MS) }
		});
		const { container } = renderTile(item, { owned: false });

		expect(container.querySelector("s.price-old")).toHaveTextContent("100");
		expect(container.querySelector(".price-current")).toHaveTextContent("60");
		const flag = container.querySelector(".sale-flag");
		expect(flag).toHaveTextContent("-40%");
		expect(flag?.classList.contains("pixel-bordered")).toBe(true);
	});

	it("marks an equipped item with a check", () => {
		const { container } = renderTile(eyesItem(), { equipped: true });
		const tile = tileButton(container);

		expect(tile.getAttribute("data-equipped")).toBe("true");
		expect(container.querySelector(".tile-equipped")).toHaveTextContent("✓");
		expect(tile.getAttribute("aria-label")).toContain("Equipped");
	});

	it("draws the equipped check as a centred pixel square", () => {
		const { container } = renderTile(eyesItem(), { equipped: true });
		const badge = container.querySelector(".tile-equipped");

		expect(badge).toHaveClass("pixel-bordered");
		expect(tileSource).toMatch(
			/\.tile-equipped\s*\{[^}]*place-items:\s*center;[^}]*width:\s*1\.5rem;[^}]*height:\s*1\.5rem;/s
		);
	});

	it("leaves the check off an item that is not equipped", () => {
		const { container } = renderTile(eyesItem());

		expect(tileButton(container).getAttribute("data-equipped")).toBe("false");
		expect(container.querySelector(".tile-equipped")).toBeNull();
	});

	it("reflects the selection in aria-pressed", async () => {
		const { container, rerender } = renderTile(eyesItem(), { selected: false });
		expect(tileButton(container).getAttribute("aria-pressed")).toBe("false");
		expect(tileButton(container).getAttribute("data-selected")).toBe("false");

		await rerender({ selected: true });
		expect(tileButton(container).getAttribute("aria-pressed")).toBe("true");
		expect(tileButton(container).getAttribute("data-selected")).toBe("true");
	});

	it("shows a NEW dot", () => {
		const { container } = renderTile(eyesItem(), { isNew: true });
		expect(container.querySelector(".tile-new-dot")).toBeTruthy();
	});

	it("hides the name and art of a locked secret", () => {
		const item = eyesItem({ secret: { hint: "Win ten games" } });
		const { container } = renderTile(item, { owned: false });
		const tile = tileButton(container);

		expect(tile.getAttribute("data-state")).toBe("secret");
		expect(container.querySelector(".tile-name")).toHaveTextContent("???");
		expect(container.textContent).not.toContain("Wide");
		expect(tile.getAttribute("aria-label")).toBe("Secret item, Locked");
		expect(container.querySelector(".tile-silhouette")).toBeTruthy();
		expect(container.querySelector(".item-stage")).toBeNull();
		expect(baked.set).not.toHaveBeenCalled();
		expect(container.querySelector("img")).toBeNull();
		expect(container.innerHTML).not.toContain("uni_eyes_wide");
		expect(container.innerHTML).not.toContain("uni:eyes_wide");
		expect(tile.getAttribute("data-item-id")).toBe("secret:2");
	});

	it("shows the real id of a secret once it is owned", () => {
		const item = eyesItem({ secret: { hint: "Win ten games" } });
		const { container } = renderTile(item, { owned: true });
		expect(tileButton(container).getAttribute("data-item-id")).toBe("uni:eyes_wide");
	});

	it("hides the poster art of a locked secret card face", () => {
		const item = cardFaceItem({ secret: { hint: "Find it" } });
		const { container } = renderTile(item, { owned: false });

		expect(container.querySelector("img")).toBeNull();
		expect(container.innerHTML).not.toContain("uni_face_neon");
	});

	it("shows an owned secret with its name and art", () => {
		const item = eyesItem({ secret: { hint: "Win ten games" } });
		const { container } = renderTile(item, { owned: true });

		expect(tileButton(container).getAttribute("data-state")).toBe("owned");
		expect(container.querySelector(".tile-name")).toHaveTextContent("Wide eyes");
		expect(container.querySelector(".item-stage")).toBeTruthy();
	});

	it("calls onselect once on click", async () => {
		const onselect = vi.fn();
		const { container } = renderTile(eyesItem(), { onselect });

		await fireEvent.click(tileButton(container));
		expect(onselect).toHaveBeenCalledTimes(1);
	});

	it("calls onselect once on Enter", async () => {
		const onselect = vi.fn();
		const { container } = renderTile(eyesItem(), { onselect });

		await fireEvent.keyDown(tileButton(container), { key: "Enter" });
		expect(onselect).toHaveBeenCalledTimes(1);
	});

	it("draws an avatar part on the decorative isolated stage", () => {
		const { container } = renderTile(eyesItem());

		const stage = container.querySelector(".item-stage");
		expect(stage?.getAttribute("data-mode")).toBe("isolated");
		expect(stage?.getAttribute("role")).toBeNull();
		expect(stage?.getAttribute("aria-hidden")).toBe("true");
		expect(screen.queryByRole("img", { name: /Wide eyes/ })).toBeNull();
	});

	it("wears the part on the viewer in Avatar mode", () => {
		const { container } = renderTile(eyesItem(), { iconMode: "avatar" });

		const stage = container.querySelector(".item-stage");
		expect(stage?.getAttribute("data-mode")).toBe("onme");
		expect(stage?.getAttribute("aria-hidden")).toBe("true");
	});

	it("keeps a set on its poster in Avatar mode", () => {
		const { container } = renderTile(setItem(), { iconMode: "avatar" });

		expect(container.querySelector(".item-stage")?.getAttribute("data-mode")).toBe("poster");
	});

	it("composes the face and its border in a card face thumbnail", () => {
		const { container } = renderTile(cardFaceItem());

		const face = container.querySelector(".tile-face .skin-face");
		expect(face?.getAttribute("data-face")).toBe("7");
		expect(face?.innerHTML).toContain("/assets/cards/faces/uni_face_neon/7.png");
		expect(face?.innerHTML).toContain("/assets/cards/faces/uni_face_neon/border.png");
		expect(container.querySelector("img.stage-poster")).toBeNull();
	});

	it("draws the composed card face on a locked tile too", () => {
		const { container } = renderTile(cardFaceItem(), { owned: false });

		expect(tileButton(container).getAttribute("data-state")).toBe("locked");
		expect(container.querySelector(".tile-face .skin-face")).toBeTruthy();
		expect(container.querySelector(".skin-face")?.innerHTML).toContain("/border.png");
	});

	it("falls back to the poster when the skin defines no face art", () => {
		const item = cardFaceItem({
			asset: {
				kind: "still",
				path: "cards",
				bob: [
					[0, 0],
					[0, 0],
					[0, 0],
					[0, 0],
					[0, 0]
				],
				faces: {}
			}
		});
		const { container } = renderTile(item);

		expect(container.querySelector(".skin-face")).toBeNull();
		const image = container.querySelector<HTMLImageElement>("img.stage-poster");
		expect(image?.getAttribute("src")).toContain("/assets/cards/7.png");
	});

	it("names the tile with the item and its state", () => {
		const { container } = renderTile(eyesItem({ price: 50 }), { owned: false });
		expect(tileButton(container).getAttribute("aria-label")).toMatch(/^Wide eyes, Locked/);
	});

	it("keeps square pixel art, a 44px target and reduced motion", () => {
		expect(tileSource).toMatch(/aspect-ratio:\s*1/);
		expect(tileSource).toMatch(/image-rendering:\s*pixelated/);
		expect(tileSource).not.toMatch(/container-type/);
		expect(tileSource).toMatch(/min-height:\s*44px/);
		expect(tileSource).toMatch(/prefers-reduced-motion/);
		expect(tileSource).toMatch(/brightness\(0\)/);
	});
});

describe("ItemStage decorative", () => {
	it("drops the stage role and name and lets clicks through", () => {
		const { container } = render(ItemStage, {
			props: {
				item: eyesItem(),
				viewer: fullLoadout(),
				owned: true,
				mode: "isolated",
				decorative: true
			}
		});

		const stage = container.querySelector<HTMLElement>(".item-stage")!;
		expect(stage.getAttribute("role")).toBeNull();
		expect(stage.getAttribute("aria-label")).toBeNull();
		expect(stage.getAttribute("aria-hidden")).toBe("true");
		expect(stage.getAttribute("data-decorative")).toBe("true");
	});
});
