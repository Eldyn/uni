import { afterEach, describe, expect, it } from "vitest";
import { getCatalogue, resetContentCache, setCatalogueForTest } from "$lib/avatar/catalogue";
import type { CatalogueItem } from "$lib/avatar/types";
import {
	cardBackUrl,
	cardFaceUrl,
	cardFaceUrlCandidates,
	glyphUrlCandidates,
	tableArtUrl
} from "$lib/cards/skinPaths";

const CONTENT_HASH = "d".repeat(64);
const STILL_BOB: [number, number][] = [
	[0, 0],
	[0, 0],
	[0, 0],
	[0, 0],
	[0, 0]
];

function installSkin(path: string, faces: Record<string, string>): void {
	const skin = {
		id: "uni:card_face_test",
		slot: "card_face",
		name: "Test",
		asset: { kind: "still", path, bob: STILL_BOB, faces },
		regions: 0,
		tint: "none",
		rarity: "rare",
		price: 400
	} as CatalogueItem;
	const catalogue = getCatalogue();
	setCatalogueForTest({ ...catalogue, items: [...catalogue.items, skin] });
}

afterEach(() => {
	resetContentCache();
});

describe("skinPaths", () => {
	it("uses the base face when no skin is equipped", () => {
		expect(cardFaceUrl("7", null)).toBe("/assets/cards/7.png");
	});

	it("uses the base face for an unknown skin", () => {
		expect(cardFaceUrl("7", "uni:not_a_card")).toBe("/assets/cards/7.png");
	});

	it("uses the catalogue folder for an equipped face skin", () => {
		expect(cardFaceUrl("7", "uni:card_face_midnight")).toBe("/assets/cards/skins/midnight/7.png");
	});

	it("uses the per-face art of a skin before its folder", () => {
		installSkin("cards/skins/test", { skip: "cards/skins/test/skip_alt.png" });
		expect(cardFaceUrl("skip", "uni:card_face_test")).toBe("/assets/cards/skins/test/skip_alt.png");
		expect(cardFaceUrl("7", "uni:card_face_test")).toBe("/assets/cards/skins/test/7.png");
	});

	it("serves a live-content face from the content store", () => {
		installSkin("cards", { "+2": `content:${CONTENT_HASH}` });
		expect(cardFaceUrl("+2", "uni:card_face_test")).toBe(`/content/a/${CONTENT_HASH}.png`);
	});

	it("tries the per-face art, then the folder, then the base art", () => {
		installSkin("cards/skins/test", { skip: "cards/skins/test/skip_alt.png" });
		expect(cardFaceUrlCandidates("skip", "uni:card_face_test")).toEqual([
			"/assets/cards/skins/test/skip_alt.png",
			"/assets/cards/skins/test/skip.png",
			"/assets/cards/skip.png"
		]);
		expect(cardFaceUrlCandidates("7", "uni:card_face_midnight")).toEqual([
			"/assets/cards/skins/midnight/7.png",
			"/assets/cards/7.png"
		]);
		expect(cardFaceUrlCandidates("7", null)).toEqual(["/assets/cards/7.png"]);
	});

	it("draws an undefined face of a base-folder skin from the base art once", () => {
		installSkin("cards", { skip: "cards/skins/test/skip_alt.png" });
		expect(cardFaceUrlCandidates("7", "uni:card_face_test")).toEqual(["/assets/cards/7.png"]);
	});

	it("uses the base back when no skin is equipped", () => {
		expect(cardBackUrl(null)).toBe("/assets/cards/back.png");
	});

	it("gives an equipped skin no base glyph to fall back to", () => {
		expect(glyphUrlCandidates("7", null)).toEqual(["/assets/cards/glyph/7.png"]);
		expect(glyphUrlCandidates("7", "uni:card_face_unknown")).toEqual([]);
		expect(glyphUrlCandidates("7", "uni:card_face_midnight")).toEqual([
			"/assets/cards/skins/midnight/glyph/7.png"
		]);
	});
	it("uses the catalogue asset for an equipped back skin", () => {
		expect(cardBackUrl("uni:card_back_stars")).toBe("/assets/cards/backs/stars.png");
	});

	it("resolves a table art path under /assets/ or in the content store", () => {
		expect(tableArtUrl("playmat/dusk.png")).toBe("/assets/playmat/dusk.png");
		expect(tableArtUrl(`content:${CONTENT_HASH}`)).toBe(`/content/a/${CONTENT_HASH}.png`);
	});
});
