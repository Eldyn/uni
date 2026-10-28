import { describe, expect, it } from "vitest";
import {
	defaultPaletteId,
	isPaletteBuyable,
	isPaletteLocked,
	isPaletteOwned,
	isSwatchOwned,
	lockedSwatchIds,
	paletteOfSwatch,
	palettePrice
} from "$lib/avatar/palettes";
import type { Palette } from "$lib/avatar/types";

const BASIC: Palette = {
	id: "basic",
	name: "Basic",
	price: 0,
	starter: true,
	swatches: [
		{ id: "basic:red", hex: "#e84a4a" },
		{ id: "basic:none", hex: "#000000", pattern: "none" }
	]
};
const NEON: Palette = {
	id: "uni:neon",
	name: "Neon",
	price: 250,
	swatches: [
		{ id: "uni:neon:hot", hex: "#ff2d95" },
		{ id: "uni:neon:volt", hex: "#00e5ff" }
	]
};
const ALL = [NEON, BASIC];

describe("palettes", () => {
	it("finds the palette of a swatch", () => {
		expect(paletteOfSwatch(ALL, "uni:neon:volt")?.id).toBe("uni:neon");
		expect(paletteOfSwatch(ALL, "nope")).toBeUndefined();
		expect(paletteOfSwatch(ALL, undefined)).toBeUndefined();
	});
	it("locks a palette only when every swatch is locked", () => {
		expect(isPaletteLocked(NEON, new Set(["uni:neon:hot"]))).toBe(false);
		expect(isPaletteLocked(NEON, new Set(["uni:neon:hot", "uni:neon:volt"]))).toBe(true);
	});
	it("defaults to the swatch palette, else the first palette not locked", () => {
		const locked = new Set(["uni:neon:hot", "uni:neon:volt"]);
		expect(defaultPaletteId(ALL, "uni:neon:hot", locked)).toBe("uni:neon");
		expect(defaultPaletteId(ALL, "", locked)).toBe("basic");
	});

	it("owns a starter palette and a palette whose id is owned", () => {
		expect(isPaletteOwned(BASIC, new Set())).toBe(true);
		expect(isPaletteOwned(NEON, new Set())).toBe(false);
		expect(isPaletteOwned(NEON, new Set(["uni:neon"]))).toBe(true);
	});
	it("owns a swatch through its palette, its own id, or a starter palette", () => {
		const hot = NEON.swatches[0];
		expect(isSwatchOwned(NEON, hot, new Set())).toBe(false);
		expect(isSwatchOwned(NEON, hot, new Set(["uni:neon"]))).toBe(true);
		expect(isSwatchOwned(NEON, hot, new Set(["uni:neon:hot"]))).toBe(true);
		expect(isSwatchOwned(NEON, NEON.swatches[1], new Set(["uni:neon:hot"]))).toBe(false);
		expect(isSwatchOwned(BASIC, BASIC.swatches[0], new Set())).toBe(true);
	});
	it("lists locked swatches, never starters or the none pattern", () => {
		expect(lockedSwatchIds(ALL, new Set())).toEqual(new Set(["uni:neon:hot", "uni:neon:volt"]));
		expect(lockedSwatchIds(ALL, new Set(["uni:neon:hot"]))).toEqual(new Set(["uni:neon:volt"]));
		expect(lockedSwatchIds(ALL, new Set(["uni:neon"]))).toEqual(new Set());
	});
	it("prices a palette, null for a starter or an unpriced one", () => {
		expect(palettePrice(NEON)).toBe(250);
		expect(palettePrice(BASIC)).toBeNull();
		expect(palettePrice({ ...NEON, price: 0 })).toBeNull();
	});
	it("sells a paid palette until the account owns it", () => {
		expect(isPaletteBuyable(NEON, new Set())).toBe(true);
		expect(isPaletteBuyable(NEON, new Set(["uni:neon"]))).toBe(false);
		expect(isPaletteBuyable(BASIC, new Set())).toBe(false);
		expect(isPaletteBuyable({ ...NEON, price: 0 }, new Set())).toBe(false);
	});
});
