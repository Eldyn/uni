// The built-in Default entries of the table sections: one per cosmetic slot,
// never sold, with the standard art the game shows for an empty slot.

import { describe, expect, it } from "vitest";
import { cardBackUrl, cardFaceUrl } from "$lib/cards/skinPaths";
import { playmatUrls } from "$lib/components/game/three/playmatSrc";
import {
	defaultArtUrl,
	defaultEntries,
	defaultEntryId,
	isDefaultEntryId
} from "$lib/collection/defaultEntries";

describe("defaultEntries", () => {
	it("gives the cards section a face and a back default, in slot order", () => {
		expect(defaultEntries("cards").map((entry) => entry.slot)).toEqual(["card_face", "card_back"]);
	});

	it("gives board and background one default each", () => {
		expect(defaultEntries("board").map((entry) => entry.slot)).toEqual(["playmat"]);
		expect(defaultEntries("background").map((entry) => entry.slot)).toEqual(["background"]);
	});

	it("gives the rule sets, palettes and effects no default", () => {
		expect(defaultEntries("rules")).toEqual([]);
		expect(defaultEntries("palettes")).toEqual([]);
		expect(defaultEntries("fx")).toEqual([]);
	});

	it("uses ids no catalogue item can use", () => {
		const id = defaultEntryId("playmat");
		expect(id).toBe("default:playmat");
		expect(isDefaultEntryId(id)).toBe(true);
		expect(isDefaultEntryId("uni:playmat_dusk")).toBe(false);
		expect(defaultEntries("board")[0].id).toBe(id);
	});
});

describe("defaultArtUrl", () => {
	it("shows the base card art the game draws with no skin", () => {
		expect(defaultArtUrl("card_face")).toBe(cardFaceUrl("7", null));
		expect(defaultArtUrl("card_back")).toBe(cardBackUrl(null));
	});

	it("shows the base playmat sheet", () => {
		expect(defaultArtUrl("playmat")).toBe(playmatUrls(null).desktop);
	});

	it("has no art for the background, which is the flat table colour", () => {
		expect(defaultArtUrl("background")).toBeNull();
	});
});
