import { describe, it, expect } from "vitest";
import shopSource from "../../components/shop/ShopScreen.svelte?raw";
import collectionSource from "../../components/customisation/CustomisationScreen.svelte?raw";
import backdropSource from "../../components/shop/ShopBackdrop.svelte?raw";
import shellSource from "../../components/shell/ShellFrame.svelte?raw";

describe("backdrop screens", () => {
	it("fill the scroll area with the flat base color", () => {
		expect(shopSource).toContain(
			'<div class="shop-screen" style:background-color={hexToCss(storeTheme.palette.homeBase)}>'
		);
		expect(collectionSource).toContain(
			'<div class="customisation-screen" style:background-color={hexToCss(storeTheme.palette.homeBase)}>'
		);
	});

	it("keep the dim API in the shell that owns the shared backdrop", () => {
		expect(shellSource).toContain("<ShopBackdrop dim={backdropDim} />");
		expect(shellSource).toContain("shop: 0.15");
		expect(shellSource).toContain("collection: 0.45");
		expect(shopSource).not.toContain("<ShopBackdrop");
		expect(collectionSource).not.toContain("<ShopBackdrop");
	});

	it("keep the backdrop out of the module the shell loads at boot", () => {
		expect(shellSource).not.toMatch(/^import ShopBackdrop from/m);
		expect(shellSource).toContain("loadShopBackdrop()");
	});

	it("add no gradient or pseudo-element overlay", () => {
		for (const source of [shopSource, collectionSource, backdropSource]) {
			expect(source).not.toMatch(/linear-gradient|radial-gradient|::before|::after/);
		}
	});
});
