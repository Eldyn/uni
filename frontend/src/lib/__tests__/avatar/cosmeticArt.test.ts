import { describe, expect, it } from "vitest";
import { getItem } from "$lib/avatar/catalogue";
import { cosmeticArtUrl } from "$lib/avatar/cosmeticArt";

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

	it("is null for an avatar item", () => {
		expect(artOf("uni:classic")).toBeNull();
	});
});
