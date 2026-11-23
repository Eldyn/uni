// The item view preview stage: an avatar part shows alone on a grey dummy
// zoomed on its real art (isolated) or worn on the viewer (on me); a table
// cosmetic shows its own art and a set its hero image (poster).

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen, waitFor } from "@testing-library/svelte";
import type { ArtBounds } from "$lib/avatar/artBounds";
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

/** Art boxes as the real assets land on the round shape (see artBounds.test.ts). */
const ART_BOUNDS: Record<string, ArtBounds | null> = {
	"uni:eyes_wide": { left: 26, top: 16, right: 71, bottom: 35 },
	"uni:hat_cap": { left: 58, top: 2, right: 96, bottom: 35 },
	"uni:mask_bandit": { left: 62, top: 44, right: 96, bottom: 58 },
	"uni:body_scarf": { left: 30, top: 40, right: 66, bottom: 66 },
	"uni:motif_patches": { left: 0, top: 0, right: 96, bottom: 96 }
};

const boundsLoader = vi.hoisted(() => ({ load: vi.fn() }));

vi.mock("$lib/avatar/artBoundsLoader", () => ({
	loadItemArtBounds: boundsLoader.load
}));

vi.mock("$components/shop/GamePreviewStage.svelte", async () => {
	const { default: stage } = await import("./MockGamePreviewStage.svelte");
	return { default: stage };
});

import ItemStage from "$components/shop/ItemStage.svelte";
import { stageProbe } from "./stageProbe";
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

async function isolatedSprite(container: HTMLElement): Promise<HTMLElement> {
	await waitFor(() => expect(container.querySelector(".stage-sprite")).toBeTruthy());
	return container.querySelector<HTMLElement>(".stage-sprite")!;
}

function spriteBox(sprite: HTMLElement): { size: number; x: number; y: number } {
	const [x, y] = (sprite.style.transform.match(/-?\d+(\.\d+)?/g) ?? []).map(Number);
	return { size: parseFloat(sprite.style.width), x, y };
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
	boundsLoader.load.mockReset();
	boundsLoader.load.mockImplementation((item: CatalogueItem) =>
		Promise.resolve(ART_BOUNDS[item.id] ?? null)
	);
	baked.set.mockClear();
	baked.destroy.mockClear();
	stageProbe.reset();
});

afterEach(() => {
	cleanup();
	vi.restoreAllMocks();
});

describe("ItemStage", () => {
	it("bakes the isolated dummy and zooms on the item art", async () => {
		const item = catalogueItem("uni:eyes_wide");
		const { container } = renderStage(item, "isolated");

		expect(container.querySelector(".item-stage")?.getAttribute("data-mode")).toBe("isolated");
		expect(baked.set).toHaveBeenLastCalledWith(isolatedLoadout(item, avatarFixture()));
		expect(boundsLoader.load).toHaveBeenCalledWith(item, "uni:round");

		const viewport = isolatedViewport(item, ART_BOUNDS["uni:eyes_wide"]);
		const sprite = await isolatedSprite(container);
		expect(sprite.getAttribute("data-scale")).toBe(
			String(isolatedPixelScale(STAGE_WIDTH, viewport.span))
		);
		expect(Number(sprite.getAttribute("data-scale"))).toBeGreaterThan(1);
	});

	it("keeps the skeleton until the art box is known", () => {
		boundsLoader.load.mockReturnValue(new Promise(() => {}));
		const { container } = renderStage(catalogueItem("uni:eyes_wide"), "isolated");

		expect(container.querySelector(".stage-skeleton")).toBeTruthy();
		expect(container.querySelector(".stage-sprite")).toBeNull();
	});

	it("shows the whole frame when the art box cannot be loaded", async () => {
		boundsLoader.load.mockResolvedValue(null);
		const { container } = renderStage(catalogueItem("uni:eyes_wide"), "isolated");

		const sprite = await isolatedSprite(container);
		expect(sprite.getAttribute("data-scale")).toBe(String(wholePixelScale(STAGE_WIDTH)));
	});

	it.each(Object.keys(ART_BOUNDS))(
		"shows all of the %s art and leaves no gap a zoom could fill",
		async (id) => {
			const bounds = ART_BOUNDS[id]!;
			const { container } = renderStage(catalogueItem(id), "isolated");
			const sprite = await isolatedSprite(container);
			const { size, x, y } = spriteBox(sprite);
			const pixel = Number(sprite.getAttribute("data-scale"));

			if (size >= STAGE_WIDTH) {
				expect(x).toBeLessThanOrEqual(0);
				expect(y).toBeLessThanOrEqual(0);
				expect(x + size).toBeGreaterThanOrEqual(STAGE_WIDTH);
				expect(y + size).toBeGreaterThanOrEqual(STAGE_WIDTH);
			} else {
				expect(pixel).toBe(wholePixelScale(STAGE_WIDTH));
				expect(x).toBe(Math.round((STAGE_WIDTH - size) / 2));
			}

			expect(x + bounds.left * pixel).toBeGreaterThanOrEqual(0);
			expect(y + bounds.top * pixel).toBeGreaterThanOrEqual(0);
			expect(x + bounds.right * pixel).toBeLessThanOrEqual(STAGE_WIDTH);
			expect(y + bounds.bottom * pixel).toBeLessThanOrEqual(STAGE_WIDTH);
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

	it("shows the art of a card face as a gallery of its faces", () => {
		const { container } = renderStage(cardFaceItem(), "poster");

		expect(container.querySelector(".stage-poster")).toBeNull();
		expect(container.querySelector(".stage-sprite")).toBeNull();
		expect(screen.getByRole("img", { name: "Neon, 7" })).toBeTruthy();
		expect(screen.getByRole("radiogroup", { name: "Card faces" })).toBeTruthy();
	});

	it("keeps a decorative card face stage a still poster", () => {
		const { container } = render(ItemStage, {
			props: {
				item: cardFaceItem(),
				viewer: fullLoadout(),
				owned: false,
				mode: "poster",
				decorative: true
			}
		});

		expect(container.querySelector(".stage-poster")?.getAttribute("src")).toBe(
			"/assets/cards/faces/uni_face_neon/7.png"
		);
		expect(container.querySelector(".skin-gallery")).toBeNull();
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

	it("names the stage with the item and the preview mode", async () => {
		const item = catalogueItem("uni:eyes_wide");
		const { rerender } = renderStage(item, "isolated");
		expect(screen.getByRole("img", { name: "Wide eyes, Isolated" })).toBeTruthy();

		await rerender({ item, viewer: fullLoadout(), owned: false, mode: "onme" });
		expect(screen.getByRole("img", { name: "Wide eyes, On me" })).toBeTruthy();
	});

	it("names a poster stage with the item alone", () => {
		renderStage(catalogueItem("uni:set_suit"), "poster");

		expect(screen.getByRole("img", { name: "Suit" })).toBeTruthy();
	});

	it("draws the pixel art without smoothing", () => {
		expect(stageSource).toMatch(/image-rendering:\s*pixelated/);
		expect(stageSource).toMatch(/prefers-reduced-motion/);
	});

	it("fills the stage with a backdrop poster", () => {
		const item = {
			id: "uni:backdrop_midnight",
			slot: "background",
			name: "Midnight",
			asset: { kind: "still", path: "backdrops/midnight.png" },
			regions: 0,
			rarity: "common",
			price: 200
		} as CatalogueItem;
		const { container } = renderStage(item, "poster");
		const poster = container.querySelector<HTMLImageElement>("img.stage-poster")!;

		expect(poster.getAttribute("data-slot")).toBe("background");
		expect(poster.getAttribute("src")).toBe("/assets/backdrops/midnight.png");
		const coverRule =
			stageSource.match(/\.stage-poster\[data-slot="background"\]\s*\{([^}]*)\}/)?.[1] ?? "";
		expect(coverRule).toMatch(/padding:\s*0/);
		expect(coverRule).toMatch(/object-fit:\s*cover/);
	});

	it("draws a playmat poster at the felt's own size", () => {
		const item = {
			id: "uni:playmat_dusk",
			slot: "playmat",
			name: "Dusk",
			asset: { kind: "still", path: "playmat/dusk.png" },
			regions: 0,
			rarity: "rare",
			price: 500
		} as CatalogueItem;
		const { container } = renderStage(item, "poster");
		const poster = container.querySelector<HTMLImageElement>("img.stage-poster")!;

		expect(poster.getAttribute("data-slot")).toBe("playmat");
		expect(poster.getAttribute("style")).toContain("--mat-poster-width");
		const boardRule =
			stageSource.match(/\.stage-poster\[data-slot="playmat"\]\s*\{([^}]*)\}/)?.[1] ?? "";
		expect(boardRule).toMatch(/width:\s*var\(--mat-poster-width\)/);
		expect(boardRule).toMatch(/height:\s*auto/);
		expect(boardRule).toMatch(/padding:\s*0/);
		expect(boardRule).toMatch(/var\(--mat-poster-shift\)/);
	});

	it("keeps a set poster inside its frame, so avatar art is unaffected", () => {
		const { container } = renderStage(catalogueItem("uni:set_suit"), "poster");
		const poster = container.querySelector<HTMLImageElement>("img.stage-poster")!;

		expect(poster.getAttribute("data-slot")).toBe("set");
		expect(poster.getAttribute("style") ?? "").not.toContain("--mat-poster-width");
		const baseRule = stageSource.match(/\n\t\.stage-poster\s*\{([^}]*)\}/)?.[1] ?? "";
		expect(baseRule).toMatch(/padding:\s*8%/);
		expect(baseRule).toMatch(/object-fit:\s*contain/);
	});

	it("draws the caller's title as a backdrop behind the art", () => {
		const { container } = render(ItemStage, {
			props: {
				item: catalogueItem("uni:set_suit"),
				viewer: fullLoadout(),
				owned: false,
				mode: "poster",
				backdropTitle: "Suit"
			}
		});

		const title = container.querySelector(".stage-title");
		expect(title?.textContent?.trim()).toBe("Suit");
		expect(title?.getAttribute("aria-hidden")).toBe("true");
		expect(container.querySelector(".item-stage")?.getAttribute("role")).toBeNull();
		expect(screen.getByRole("img", { name: "Suit" })).toBeTruthy();
		const titleRule = stageSource.match(/\n\t\.stage-title\s*\{([^}]*)\}/)?.[1] ?? "";
		expect(titleRule).toMatch(/z-index:\s*0/);
		expect(titleRule).toMatch(/font-family:\s*var\(--pypx\)/);
		expect(titleRule).toMatch(/font-weight:\s*800/);
		expect(titleRule).toMatch(/var\(--backdrop-text\)/);
		expect(stageSource).toMatch(/\.stage-poster\s*\{[^}]*z-index:\s*1/);
	});

	it("draws no backdrop title when the caller keeps it in the info column", () => {
		const { container } = renderStage(catalogueItem("uni:set_suit"), "poster");

		expect(container.querySelector(".stage-title")).toBeNull();
	});

	it("expands the art preview in place and closes on Escape", async () => {
		const { container } = renderStage(catalogueItem("uni:set_suit"), "poster");
		const stage = container.querySelector<HTMLElement>(".item-stage")!;
		const control = screen.getByRole("button", { name: /^Fullscreen/ });

		await fireEvent.click(control);

		expect(stage.classList.contains("is-fullscreen")).toBe(true);
		expect(control.getAttribute("aria-expanded")).toBe("true");
		expect(document.activeElement).toBe(control);

		await fireEvent.keyDown(window, { key: "Escape" });

		expect(stage.classList.contains("is-fullscreen")).toBe(false);
		expect(document.activeElement).toBe(control);
	});

	it("shows no fullscreen control on a decorative tile stage", () => {
		render(ItemStage, {
			props: {
				item: catalogueItem("uni:set_suit"),
				viewer: fullLoadout(),
				owned: false,
				mode: "poster",
				decorative: true
			}
		});

		expect(screen.queryByRole("button", { name: /Fullscreen/ })).toBeNull();
	});

	describe("game mode", () => {
		function playmatItem(): CatalogueItem {
			return {
				id: "uni:playmat_dusk",
				slot: "playmat",
				name: "Dusk",
				asset: { kind: "still", path: "playmat/dusk.png" },
				regions: 0,
				rarity: "rare",
				price: 500
			} as CatalogueItem;
		}

		it("shows the game preview with the item as the override", async () => {
			const { container } = renderStage(cardFaceItem(), "game");

			await waitFor(() => expect(stageProbe.live).toHaveLength(1));
			expect(stageProbe.latest?.override).toEqual({ card_face: "uni:face_neon" });
			expect(stageProbe.latest?.posterUrl).toBe("/assets/cards/faces/uni_face_neon/7.png");
			expect(container.querySelector(".item-stage")?.getAttribute("data-mode")).toBe("game");
			expect(container.querySelector(".stage-poster")).toBeNull();
		});

		it("names the game stage with the item, in game", async () => {
			renderStage(playmatItem(), "game");

			await waitFor(() => expect(stageProbe.live).toHaveLength(1));
			expect(screen.getByRole("img", { name: "Dusk, in game" })).toBeInTheDocument();
			expect(screen.getAllByRole("img")).toHaveLength(1);
		});

		it("does not bake an avatar under the game preview", async () => {
			renderStage(playmatItem(), "game");

			await waitFor(() => expect(stageProbe.live).toHaveLength(1));
			expect(baked.set).not.toHaveBeenCalledWith(expect.anything());
		});

		it("unmounts the game preview when the mode goes back to the art", async () => {
			const { rerender, container } = renderStage(playmatItem(), "game");
			await waitFor(() => expect(stageProbe.live).toHaveLength(1));

			await rerender({ mode: "poster" });

			expect(stageProbe.live).toHaveLength(0);
			expect(container.querySelector(".stage-poster")?.getAttribute("src")).toBe(
				"/assets/playmat/dusk.png"
			);
		});

		it("keeps the game box frameless", () => {
			const rule = stageSource.match(/\.item-stage\[data-mode="game"\]\s*\{([^}]*)\}/)?.[1] ?? "";
			expect(rule).toMatch(/border:\s*none/);
			expect(rule).toMatch(/background:\s*none/);
			const wide = stageSource.match(/\.item-stage\[data-wide="true"\]\s*\{([^}]*)\}/)?.[1] ?? "";
			expect(wide).toMatch(/aspect-ratio:\s*4 \/ 3/);
		});
	});
});
