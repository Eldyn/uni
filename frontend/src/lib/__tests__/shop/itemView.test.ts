import { describe, expect, it } from "vitest";
import { getCatalogue } from "$lib/avatar/catalogue";
import { FRAME_SIZE } from "$lib/avatar/types";
import type { AvatarSlot, CatalogueItem, Socket } from "$lib/avatar/types";
import { storefrontBase } from "$lib/avatar/previewLoadout";
import {
	ART_MARGIN,
	DUMMY_SKIN_SWATCH,
	MIN_SPAN,
	WHOLE_FRAME,
	defaultPreviewMode,
	isolatedLoadout,
	isolatedPixelScale,
	isolatedViewport,
	hasWideStage,
	offeredPreviewModes,
	previewModesFor,
	stillPreviewMode,
	tilePreviewMode
} from "$lib/shop/itemView";

function itemInSlot(slot: AvatarSlot, socket?: Socket): CatalogueItem {
	return {
		id: `uni:${slot}_x`,
		slot,
		name: slot,
		asset: { kind: "strip", path: "x.png" },
		regions: 0,
		rarity: "common",
		price: 10,
		...(socket ? { socket } : {})
	};
}

function saturationOf(hex: string): number {
	const [red, green, blue] = [1, 3, 5].map(
		(start) => parseInt(hex.slice(start, start + 2), 16) / 255
	);
	const high = Math.max(red, green, blue);
	const low = Math.min(red, green, blue);
	const lightness = (high + low) / 2;
	if (high === low) return 0;
	return (high - low) / (1 - Math.abs(2 * lightness - 1));
}

describe("previewModesFor", () => {
	it("offers isolated and on-me for a part", () => {
		expect(previewModesFor(itemInSlot("eyes"), true)).toEqual(["isolated", "onme"]);
	});

	it("offers only the poster for a set", () => {
		expect(previewModesFor(itemInSlot("set"), true)).toEqual(["poster"]);
	});

	it.each(["card_face", "card_back", "playmat", "background"] as const)(
		"offers the game, then the art, for %s",
		(slot) => {
			expect(previewModesFor(itemInSlot(slot), true)).toEqual(["game", "poster"]);
		}
	);

	it.each(["card_face", "card_back", "playmat", "background"] as const)(
		"offers only the art for %s when the game preview cannot run",
		(slot) => {
			expect(previewModesFor(itemInSlot(slot), false)).toEqual(["poster"]);
		}
	);

	it.each(["fx_draw", "fx_win"] as const)("offers only the poster for %s", (slot) => {
		expect(previewModesFor(itemInSlot(slot), true)).toEqual(["poster"]);
	});
});

describe("offeredPreviewModes", () => {
	it.each(["card_face", "card_back", "playmat", "background"] as const)(
		"keeps the game and the art on the picker for %s without a runnable game",
		(slot) => {
			expect(offeredPreviewModes(itemInSlot(slot))).toEqual(["game", "poster"]);
		}
	);

	it.each([
		["eyes", ["isolated", "onme"]],
		["set", ["poster"]],
		["fx_draw", ["poster"]]
	] as const)("offers %s the modes %j", (slot, modes) => {
		expect(offeredPreviewModes(itemInSlot(slot))).toEqual(modes);
	});
});

describe("defaultPreviewMode", () => {
	it("opens a table cosmetic on the game while the game preview can run", () => {
		expect(defaultPreviewMode(["game", "poster"], true)).toBe("game");
	});

	it("opens a table cosmetic on the art when the game preview cannot run", () => {
		expect(defaultPreviewMode(["game", "poster"], false)).toBe("poster");
	});

	it("never opens on the game for a single art mode", () => {
		expect(defaultPreviewMode(["poster"], false)).toBe("poster");
	});

	it("opens a part on its first mode", () => {
		expect(defaultPreviewMode(["isolated", "onme"], false)).toBe("isolated");
	});
});

describe("hasWideStage", () => {
	it.each(["card_face", "card_back", "playmat", "background"] as const)(
		"gives %s a 4:3 stage",
		(slot) => {
			expect(hasWideStage(itemInSlot(slot))).toBe(true);
		}
	);

	it.each(["eyes", "set", "fx_draw"] as const)("keeps %s square", (slot) => {
		expect(hasWideStage(itemInSlot(slot))).toBe(false);
	});
});

describe("stillPreviewMode", () => {
	it.each([
		["eyes", "isolated"],
		["set", "poster"],
		["card_face", "poster"],
		["playmat", "poster"],
		["background", "poster"]
	] as const)("gives a tile of %s the %s mode, never the game", (slot, mode) => {
		expect(stillPreviewMode(itemInSlot(slot))).toBe(mode);
	});
});

describe("tilePreviewMode", () => {
	it("keeps Item mode on the isolated dummy for a part", () => {
		expect(tilePreviewMode(itemInSlot("eyes"), "item")).toBe("isolated");
	});

	it("wears a part on the viewer in Avatar mode", () => {
		expect(tilePreviewMode(itemInSlot("eyes"), "avatar")).toBe("onme");
	});

	it.each(["set", "card_face", "playmat", "background"] as const)(
		"keeps the poster for %s in both modes",
		(slot) => {
			expect(tilePreviewMode(itemInSlot(slot), "item")).toBe("poster");
			expect(tilePreviewMode(itemInSlot(slot), "avatar")).toBe("poster");
		}
	);
});

describe("isolatedLoadout", () => {
	const catalogue = getCatalogue();
	const displayShape = storefrontBase(null).shape;

	it("wears only the item on the dummy body and skin", () => {
		const loadout = isolatedLoadout(itemInSlot("eyes"), catalogue);
		expect(loadout.shape).toBe(displayShape);
		expect(loadout.skin).toBe(DUMMY_SKIN_SWATCH);
		expect(Object.keys(loadout.slots)).toEqual(["eyes"]);
	});

	it("replaces the shape for a shape item and has no slots", () => {
		const loadout = isolatedLoadout(itemInSlot("shape"), catalogue);
		expect(loadout.shape).toBe("uni:shape_x");
		expect(loadout.skin).toBe(DUMMY_SKIN_SWATCH);
		expect(loadout.slots).toEqual({});
	});
});

describe("isolatedViewport", () => {
	const eyesBox = { left: 26, top: 16, right: 71, bottom: 35 };

	it("centres on the art box with a margin", () => {
		const view = isolatedViewport(itemInSlot("eyes"), eyesBox);
		expect(view.centerX).toBe(48.5);
		expect(view.span).toBe(45 + 2 * ART_MARGIN);
		// INFO: the box centre (25.5) moves down so the square stays in the frame.
		expect(view.centerY).toBe(view.span / 2);
	});

	it("keeps a tiny part at the minimum span", () => {
		const view = isolatedViewport(itemInSlot("mouth"), {
			left: 41,
			top: 28,
			right: 55,
			bottom: 33
		});
		expect(view.span).toBe(MIN_SPAN);
	});

	it("keeps the viewport inside the frame for art at the frame edge", () => {
		const crown = { left: 64, top: 2, right: 96, bottom: 24 };
		const view = isolatedViewport(itemInSlot("head_top", "head_top"), crown);
		expect(view.centerX + view.span / 2).toBeLessThanOrEqual(FRAME_SIZE);
		expect(view.centerY - view.span / 2).toBeGreaterThanOrEqual(0);
		expect(view.centerX - view.span / 2).toBeLessThanOrEqual(crown.left);
		expect(view.centerY + view.span / 2).toBeGreaterThanOrEqual(crown.bottom);
	});

	it("caps the span at the whole frame", () => {
		const view = isolatedViewport(itemInSlot("motif"), {
			left: 0,
			top: 0,
			right: FRAME_SIZE,
			bottom: FRAME_SIZE
		});
		expect(view).toEqual(WHOLE_FRAME);
	});

	it("shows the whole frame for a shape item or an unknown art box", () => {
		expect(isolatedViewport(itemInSlot("shape"), eyesBox)).toEqual(WHOLE_FRAME);
		expect(isolatedViewport(itemInSlot("eyes"), null)).toEqual({
			centerX: FRAME_SIZE / 2,
			centerY: FRAME_SIZE / 2,
			span: FRAME_SIZE
		});
	});
});

describe("DUMMY_SKIN_SWATCH", () => {
	const basic = getCatalogue().palettes.find((palette) => palette.id === "basic");
	const visible = (basic?.swatches ?? []).filter((swatch) => !swatch.hidden);

	it("exists in the basic palette", () => {
		expect(visible.map((swatch) => swatch.id)).toContain(DUMMY_SKIN_SWATCH);
	});

	it("is the least saturated visible basic swatch", () => {
		const lowest = Math.min(...visible.map((swatch) => saturationOf(swatch.hex)));
		const chosen = visible.find((swatch) => swatch.id === DUMMY_SKIN_SWATCH);
		expect(saturationOf(chosen?.hex ?? "#ff0000")).toBe(lowest);
	});
});

describe("isolatedPixelScale", () => {
	it("fills the stage with the viewport span at a whole pixel scale", () => {
		expect(isolatedPixelScale(360, 40)).toBe(9);
		expect(isolatedPixelScale(360, 56)).toBe(6);
		expect(isolatedPixelScale(356, 72)).toBe(4);
		expect(isolatedPixelScale(160, 56)).toBe(2);
		expect(isolatedPixelScale(160, FRAME_SIZE)).toBe(1);
	});

	it("never drops below one", () => {
		expect(isolatedPixelScale(0, 40)).toBe(1);
		expect(isolatedPixelScale(-10, 40)).toBe(1);
		expect(isolatedPixelScale(360, 0)).toBe(1);
		expect(isolatedPixelScale(Number.NaN, 40)).toBe(1);
		expect(isolatedPixelScale(Number.POSITIVE_INFINITY, 40)).toBe(1);
	});
});
