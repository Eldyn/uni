import { describe, expect, it } from "vitest";
import { getItem } from "$lib/avatar/catalogue";
import { cosmeticArtUrl } from "$lib/avatar/cosmeticArt";
import type { CatalogueItem } from "$lib/avatar/types";

function artOf(id: string): string | null {
	const item = getItem(id);
	expect(item, id).toBeDefined();
	return cosmeticArtUrl(item!);
}

describe("cosmeticArtUrl", () => {
	it("shows a card face skin by its 7 card", () => {
		expect(artOf("uni:card_face_midnight")).toBe("/assets/cards/skins/midnight/7.png");
	});

	it("shows a card back and a playmat by their asset", () => {
		expect(artOf("uni:card_back_stars")).toMatch(/^\/assets\/.+\.png$/);
		expect(artOf("uni:playmat_dusk")).toBe("/assets/playmat/dusk.png");
	});

	it("shows a background by its asset", () => {
		expect(artOf("uni:backdrop_midnight")).toBe("/assets/backdrops/midnight.png");
	});

	it("shows the skin's own 7 art when the skin maps it", () => {
		const midnight = getItem("uni:card_face_midnight")!;
		const skin = {
			...midnight,
			asset: { ...midnight.asset, faces: { "7": "cards/skins/midnight/seven_alt.png" } }
		} as CatalogueItem;
		expect(cosmeticArtUrl(skin)).toBe("/assets/cards/skins/midnight/seven_alt.png");
	});

	it("serves live-content table art from the content store", () => {
		const back = { ...getItem("uni:card_back_stars")! } as CatalogueItem;
		back.asset = { ...back.asset, path: `content:${"e".repeat(64)}` };
		expect(cosmeticArtUrl(back)).toBe(`/content/a/${"e".repeat(64)}.png`);
	});

	it("is null for an avatar item", () => {
		expect(artOf("uni:classic")).toBeNull();
	});
});
