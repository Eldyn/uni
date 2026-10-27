// The item view preview stage: an avatar part shows alone on a grey dummy
// zoomed on its socket (isolated) or worn on the viewer (on me); a table
// cosmetic shows its own art and a set its hero image (poster).

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/svelte";
import type { CatalogueItem, Loadout } from "$lib/avatar/types";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import { wholePixelScale } from "$lib/avatar/pixelScale";
import { itemPreviewLoadout } from "$lib/avatar/previewLoadout";
import {
	isolatedLoadout,
	isolatedPixelScale,
	isolatedViewport,
	type PreviewMode
} from "$lib/shop/itemView";
import { avatarFixture, fullLoadout } from "$lib/__tests__/avatar/avatarFixture";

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

import ItemStage from "$components/shop/ItemStage.svelte";
import stageSource from "../../components/shop/ItemStage.svelte?raw";

function catalogueItem(id: string): CatalogueItem {
	const item = avatarFixture().items.find((entry) => entry.id === id);
	if (!item) throw new Error(`missing fixture item ${id}`);
	return item;
}

function cardFaceItem(): CatalogueItem {
	return {
		id: "uni:face_neon",
		slot: "card_face",
		name: "Neon",
		asset: { kind: "still", path: "cards/faces/uni_face_neon" },
		regions: 0,
		rarity: "rare",
		price: 300
	} as CatalogueItem;
}

function renderStage(item: CatalogueItem, mode: PreviewMode, viewer: Loadout = fullLoadout()) {
	return render(ItemStage, { props: { item, viewer, owned: false, mode } });
}

const STAGE_WIDTH = 360;

beforeEach(() => {
	vi.spyOn(HTMLElement.prototype, "clientWidth", "get").mockImplementation(function (
		this: HTMLElement
	) {
		return this.classList.contains("item-stage") ? STAGE_WIDTH : 0;
	});
	setCatalogueForTest(avatarFixture());
	baked.url = "blob:avatar";
	baked.set.mockClear();
	baked.destroy.mockClear();
});

afterEach(() => {
	cleanup();
	vi.restoreAllMocks();
});

describe("ItemStage", () => {
	it("bakes the isolated dummy and zooms on the item socket", () => {
		const item = catalogueItem("uni:eyes_wide");
		const { container } = renderStage(item, "isolated");

		expect(container.querySelector(".item-stage")?.getAttribute("data-mode")).toBe("isolated");
		expect(baked.set).toHaveBeenLastCalledWith(isolatedLoadout(item, avatarFixture()));

		const viewport = isolatedViewport(item, "uni:round", avatarFixture());
		const sprite = container.querySelector<HTMLElement>(".stage-sprite");
		expect(sprite?.getAttribute("data-scale")).toBe(
			String(isolatedPixelScale(STAGE_WIDTH, viewport.span))
		);
		expect(sprite?.style.transform).toMatch(/translate/);
	});

	it.each(["uni:eyes_wide", "uni:hat_cap", "uni:body_scarf", "uni:motif_patches"])(
		"covers the whole stage with the zoomed %s sprite",
		(id) => {
			const { container } = renderStage(catalogueItem(id), "isolated");
			const sprite = container.querySelector<HTMLElement>(".stage-sprite")!;
			const size = parseFloat(sprite.style.width);
			const [x, y] = (sprite.style.transform.match(/-?\d+(\.\d+)?/g) ?? []).map(Number);

			expect(size).toBeGreaterThanOrEqual(STAGE_WIDTH);
			expect(x).toBeLessThanOrEqual(0);
			expect(y).toBeLessThanOrEqual(0);
			expect(x + size).toBeGreaterThanOrEqual(STAGE_WIDTH);
			expect(y + size).toBeGreaterThanOrEqual(STAGE_WIDTH);
		}
	);

	it("bakes the item on the viewer in on-me mode at full frame", () => {
		const item = catalogueItem("uni:eyes_wide");
		const viewer = fullLoadout();
		const { container } = renderStage(item, "onme", viewer);

		expect(baked.set).toHaveBeenLastCalledWith(itemPreviewLoadout(item, viewer, false));
		expect(container.querySelector(".stage-sprite")?.getAttribute("data-scale")).toBe(
			String(wholePixelScale(STAGE_WIDTH))
		);
	});

	it("shows the art of a card face as a poster", () => {
		const { container } = renderStage(cardFaceItem(), "poster");

		const image = container.querySelector<HTMLImageElement>(".stage-poster");
		expect(image?.getAttribute("src")).toContain("/assets/");
		expect(container.querySelector(".stage-sprite")).toBeNull();
	});

	it("falls back to the baked preview when a set hero image is missing", async () => {
		const item = catalogueItem("uni:set_suit");
		const { container } = renderStage(item, "poster");

		const image = container.querySelector<HTMLImageElement>(".stage-poster")!;
		expect(image.getAttribute("src")).toContain("/assets/shop/heroes/uni_set_suit.png");
		await fireEvent.error(image);

		expect(container.querySelector(".stage-poster")).toBeNull();
		expect(container.querySelector(".stage-sprite")).toBeTruthy();
		expect(baked.set).toHaveBeenLastCalledWith(itemPreviewLoadout(item, fullLoadout(), false));
	});

	it("shows a skeleton until the bake is ready", () => {
		baked.url = null;
		const { container } = renderStage(catalogueItem("uni:eyes_wide"), "isolated");

		expect(container.querySelector(".stage-skeleton")).toBeTruthy();
		expect(container.querySelector(".stage-sprite")).toBeNull();
	});

	it("bakes again when the mode changes", async () => {
		const item = catalogueItem("uni:eyes_wide");
		const viewer = fullLoadout();
		const { rerender } = renderStage(item, "isolated", viewer);
		expect(baked.set).toHaveBeenLastCalledWith(isolatedLoadout(item, avatarFixture()));

		await rerender({ item, viewer, owned: false, mode: "onme" });

		expect(baked.set).toHaveBeenLastCalledWith(itemPreviewLoadout(item, viewer, false));
	});

	it("releases the bake on unmount", () => {
		const { unmount } = renderStage(catalogueItem("uni:eyes_wide"), "isolated");
		unmount();

		expect(baked.destroy).toHaveBeenCalledTimes(1);
	});

	it("names the stage for assistive technology", () => {
		renderStage(catalogueItem("uni:eyes_wide"), "isolated");

		expect(screen.getByRole("img", { name: "Item preview" })).toBeTruthy();
	});

	it("draws the pixel art without smoothing", () => {
		expect(stageSource).toMatch(/image-rendering:\s*pixelated/);
		expect(stageSource).toMatch(/prefers-reduced-motion/);
	});
});
