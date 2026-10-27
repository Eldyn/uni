import { describe, expect, it } from "vitest";
import { getCatalogue } from "$lib/avatar/catalogue";
import { FRAME_SIZE } from "$lib/avatar/types";
import type { AvatarSlot, CatalogueItem, Socket } from "$lib/avatar/types";
import { storefrontBase } from "$lib/avatar/previewLoadout";
import {
	DUMMY_SKIN_SWATCH,
	isolatedLoadout,
	isolatedPixelScale,
	isolatedViewport,
	previewModesFor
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
		expect(previewModesFor(itemInSlot("eyes"))).toEqual(["isolated", "onme"]);
	});

	it.each(["set", "card_face", "playmat"] as const)("offers only the poster for %s", (slot) => {
		expect(previewModesFor(itemInSlot(slot))).toEqual(["poster"]);
	});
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
	const catalogue = getCatalogue();
	const shapeId = storefrontBase(null).shape;
	const sockets = catalogue.shape_sockets[shapeId];

	it("centres an item on its socket with the slot span", () => {
		const view = isolatedViewport(itemInSlot("eyes", "eyes"), shapeId, catalogue);
		expect(view.centerX).toBeCloseTo(sockets.eyes[0]);
		expect(view.span).toBe(40);
	});

	it("keeps the viewport inside the frame", () => {
		const tight = {
			...catalogue,
			shape_sockets: { s: { ...sockets, head_top: [2, 3] as [number, number] } }
		};
		const view = isolatedViewport(itemInSlot("head_top", "head_top"), "s", tight);
		expect(view.centerY - view.span / 2).toBeGreaterThanOrEqual(0);
		expect(view.centerX - view.span / 2).toBeGreaterThanOrEqual(0);
		expect(view.centerX + view.span / 2).toBeLessThanOrEqual(FRAME_SIZE);
	});

	it("falls back to body_center for a bodywear item without a socket", () => {
		const view = isolatedViewport(itemInSlot("bodywear"), shapeId, catalogue);
		const [centerX, centerY] = sockets.body_center;
		expect(view.span).toBe(72);
		expect(view.centerX).toBeGreaterThanOrEqual(view.span / 2);
		expect(Math.abs(view.centerX - centerX)).toBeLessThanOrEqual(view.span / 2);
		expect(Math.abs(view.centerY - centerY)).toBeLessThanOrEqual(view.span / 2);
	});

	it("shows the whole frame for a shape item", () => {
		expect(isolatedViewport(itemInSlot("shape"), shapeId, catalogue)).toEqual({
			centerX: FRAME_SIZE / 2,
			centerY: FRAME_SIZE / 2,
			span: FRAME_SIZE
		});
	});

	it("shows the whole frame when the shape has no socket positions", () => {
		const view = isolatedViewport(itemInSlot("eyes", "eyes"), "missing_shape", catalogue);
		expect(view).toEqual({ centerX: FRAME_SIZE / 2, centerY: FRAME_SIZE / 2, span: FRAME_SIZE });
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
