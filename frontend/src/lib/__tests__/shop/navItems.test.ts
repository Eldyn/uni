import { describe, expect, it } from "vitest";
import { GET_BLANKS_NAV_ID, collectionNavItems, shopNavItems } from "$lib/shop/navItems";
import en from "../../../../messages/en.json";
import glyphCss from "pixelarticons/fonts/pixelart-icons-font.css?raw";

const SHOP_IDS = ["home", "new", "popular", "sale", "cheapest", "wishlist", "get_blanks"];
const COLLECTION_IDS = ["avatar", "cards", "board", "rules", "background", "palettes", "fx"];

function glyphExists(icon: string): boolean {
	return glyphCss.includes(`.${icon}::before`);
}

describe("shopNavItems", () => {
	it("lists the shop feeds in order with their English labels", () => {
		const items = shopNavItems("en");
		expect(items.map((item) => item.id)).toEqual(SHOP_IDS);
		expect(items.map((item) => item.label)).toEqual([
			en.shop_feed_home,
			en.shop_feed_new,
			en.shop_feed_popular,
			en.shop_feed_sale,
			en.shop_feed_cheapest,
			en.shop_feed_wishlist,
			en.shop_blanks_add
		]);
	});

	it("ends with Get Blanks, which is not a feed", () => {
		expect(GET_BLANKS_NAV_ID).toBe("get_blanks");
		expect(shopNavItems("en").at(-1)?.id).toBe(GET_BLANKS_NAV_ID);
	});

	it("leaves Get Blanks out when asked to", () => {
		const ids = shopNavItems("en", { getBlanks: false }).map((item) => item.id);
		expect(ids).toEqual(SHOP_IDS.filter((id) => id !== GET_BLANKS_NAV_ID));
	});

	it("uses the yellow card colour and an existing glyph for every feed", () => {
		for (const item of shopNavItems("en")) {
			expect(item.color).toBe("var(--yellowCard)");
			expect(glyphExists(item.icon), item.icon).toBe(true);
		}
	});

	it("translates the labels", () => {
		expect(shopNavItems("it").map((item) => item.label)).toContain("Saldi");
	});
});

describe("collectionNavItems", () => {
	it("lists the collection sections in order with their English labels", () => {
		const items = collectionNavItems("en");
		expect(items.map((item) => item.id)).toEqual(COLLECTION_IDS);
		expect(items.map((item) => item.label)).toEqual([
			en.collection_section_avatar,
			en.collection_section_cards,
			en.collection_section_board,
			en.collection_section_rules,
			en.collection_section_background,
			en.collection_section_palettes,
			en.collection_section_fx
		]);
	});

	it("uses the accent colour and an existing glyph for every section", () => {
		for (const item of collectionNavItems("en")) {
			expect(item.color).toBe("var(--accent)");
			expect(glyphExists(item.icon), item.icon).toBe(true);
		}
	});

	it("translates the labels", () => {
		expect(collectionNavItems("it").map((item) => item.label)).toContain("Tavolo");
	});
});
