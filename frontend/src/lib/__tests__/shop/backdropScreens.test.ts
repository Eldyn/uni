import { describe, it, expect } from "vitest";
import shopSource from "../../components/shop/ShopScreen.svelte?raw";
import collectionSource from "../../components/customisation/CustomisationScreen.svelte?raw";
import backdropSource from "../../components/shop/ShopBackdrop.svelte?raw";

describe("backdrop screens", () => {
	it("fill the scroll area with the flat base color", () => {
		expect(shopSource).toContain(
			'<div class="shop-screen" style:background-color={HOME_BACKGROUND_BASE_CSS}>'
		);
		expect(collectionSource).toContain(
			'<div class="customisation-screen" style:background-color={HOME_BACKGROUND_BASE_CSS}>'
		);
	});

	it("keep the dim API at the shop and collection shares", () => {
		expect(shopSource).toContain("<ShopBackdrop dim={0.15} />");
		expect(collectionSource).toContain("<ShopBackdrop dim={0.45} />");
	});

	it("add no gradient or pseudo-element overlay", () => {
		for (const source of [shopSource, collectionSource, backdropSource]) {
			expect(source).not.toMatch(/linear-gradient|radial-gradient|::before|::after/);
		}
	});
});
