// The composed card face a collection tile draws: the representative gallery
// face, its colour and the whole pixel tile scale.

import { describe, expect, it } from "vitest";
import type { CatalogueItem, ItemAsset } from "$lib/avatar/types";
import { cardFaceThumb, cardFaceTileBox, cardFaceTileScale } from "$lib/collection/cardFaceThumb";

const BOB: [number, number][] = [
	[0, 0],
	[0, 0],
	[0, 0],
	[0, 0],
	[0, 0]
];

function asset(path: string, faces?: Record<string, string>): ItemAsset {
	return { kind: "still", path, bob: BOB, ...(faces ? { faces } : {}) };
}

function item(slot: string, itemAsset: ItemAsset): CatalogueItem {
	return {
		id: "uni:test",
		slot,
		name: "Test",
		asset: itemAsset,
		regions: 0,
		rarity: "rare",
		price: 100
	} as CatalogueItem;
}

describe("cardFaceThumb", () => {
	it("picks the 7 in blue for a full skin", () => {
		const thumb = cardFaceThumb(item("card_face", asset("cards/skins/midnight")));

		expect(thumb?.face).toBe("7");
		expect(thumb?.colour).toBe("blue");
		expect(thumb?.asset.path).toBe("cards/skins/midnight");
	});

	it("picks the first mapped face and its colour for a base-folder skin", () => {
		const thumb = cardFaceThumb(
			item(
				"card_face",
				asset("cards", {
					skip: "cards/skins/x/skip.png",
					jolly: "cards/skins/x/jolly.png"
				})
			)
		);

		expect(thumb?.face).toBe("skip");
		expect(thumb?.colour).toBe("green");
	});

	it("ignores items of another slot", () => {
		expect(cardFaceThumb(item("card_back", asset("cards/skins/midnight")))).toBeNull();
	});

	it("returns null when the skin has no face art", () => {
		expect(cardFaceThumb(item("card_face", asset("cards", {})))).toBeNull();
	});
});

describe("cardFaceTileScale", () => {
	it("fits the card at a whole pixel scale", () => {
		expect(cardFaceTileScale(136)).toBe(2);
		expect(cardFaceTileScale(60)).toBe(1);
		expect(cardFaceTileScale(0)).toBe(1);
		expect(cardFaceTileBox(2)).toEqual({ width: 86, height: 120 });
	});
});
