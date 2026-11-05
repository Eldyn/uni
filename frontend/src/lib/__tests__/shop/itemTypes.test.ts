import { describe, expect, it } from "vitest";
import { shopItemText } from "$components/shop/ItemCard.svelte";
import { SHOP_TYPES, SHOP_TYPE_META, shopTypeOf } from "$lib/shop/itemTypes";
import { COSMETIC_SLOTS, FX_SLOTS } from "$lib/avatar/types";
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
		["playmat", "board"],
		["background", "background"],
		["fx_draw", "fx"],
		["fx_win", "fx"]
	] as const)("maps %s to %s", (slot, type) => {
		expect(shopTypeOf(itemInSlot(slot))).toBe(type);
	});

	it.each([...COSMETIC_SLOTS, ...FX_SLOTS])("never maps the %s slot to avatar", (slot) => {
		expect(shopTypeOf(itemInSlot(slot))).not.toBe("avatar");
	});
});

describe("SHOP_TYPE_META", () => {
	it("lists every type in display order", () => {
		expect(SHOP_TYPES).toEqual(["avatar", "cards", "board", "background", "rules"]);
	});

	it("keeps the fx type out of the listed types", () => {
		expect(SHOP_TYPES).not.toContain("fx");
		expect(SHOP_TYPE_META.fx.labelKey).toBe("shop_type_fx");
		expect(glyphCss).toContain(`.pixelart-icons-font-${SHOP_TYPE_META.fx.glyph}::before`);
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

	it.each(SHOP_TYPES)("has a translated %s label message", (type) => {
		const { labelKey } = SHOP_TYPE_META[type];
		expect(shopItemText(labelKey, "MISSING", "en")).not.toBe("MISSING");
		expect(shopItemText(labelKey, "MISSING", "de")).not.toBe("MISSING");
	});
});
