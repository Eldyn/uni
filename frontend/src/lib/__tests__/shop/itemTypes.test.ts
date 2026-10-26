import { describe, expect, it } from "vitest";
import { SHOP_TYPES, SHOP_TYPE_META, shopTypeOf } from "$lib/shop/itemTypes";
import type { AvatarSlot, CatalogueItem } from "$lib/avatar/types";
import glyphCss from "pixelarticons/fonts/pixelart-icons-font.css?raw";

function itemInSlot(slot: AvatarSlot): CatalogueItem {
	return {
		id: `uni:${slot}_x`,
		slot,
		name: slot,
		asset: { kind: "strip", path: "x.png" },
		regions: 0,
		rarity: "common",
		price: 10
	};
}

describe("shopTypeOf", () => {
	it.each([
		["shape", "avatar"],
		["eyes", "avatar"],
		["mouth", "avatar"],
		["head_top", "avatar"],
		["mask", "avatar"],
		["bodywear", "avatar"],
		["set", "avatar"],
		["motif", "avatar"],
		["card_face", "cards"],
		["card_back", "cards"],
		["playmat", "board"]
	] as const)("maps %s to %s", (slot, type) => {
		expect(shopTypeOf(itemInSlot(slot))).toBe(type);
	});
});

describe("SHOP_TYPE_META", () => {
	it("lists every type in display order", () => {
		expect(SHOP_TYPES).toEqual(["avatar", "cards", "board", "rules"]);
	});

	it.each(SHOP_TYPES)("uses an existing pixelarticons glyph for %s", (type) => {
		const { glyph } = SHOP_TYPE_META[type];
		expect(glyphCss).toContain(`.pixelart-icons-font-${glyph}::before`);
	});

	it("gives each type its own colour", () => {
		const colours = SHOP_TYPES.map((type) => SHOP_TYPE_META[type].color);
		expect(new Set(colours).size).toBe(SHOP_TYPES.length);
	});

	it.each(SHOP_TYPES)("names the %s label key", (type) => {
		expect(SHOP_TYPE_META[type].labelKey).toBe(`shop_type_${type}`);
	});
});
