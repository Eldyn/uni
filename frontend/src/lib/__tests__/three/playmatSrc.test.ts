import { describe, expect, it } from "vitest";
import {
	PLAYMAT_POSTER_SHIFT,
	PLAYMAT_POSTER_WIDTH,
	playmatUrls
} from "$components/game/three/playmatSrc";
import { DESKTOP_MAT_SHEET } from "$components/game/layout/playmat";

const BASE = { desktop: "/assets/playmat.png", mobile: "/assets/mobile_playmat.png" };

describe("playmatUrls", () => {
	it("uses the base sheets with no skin equipped", () => {
		expect(playmatUrls(null)).toEqual(BASE);
	});

	it("uses the base sheets for an unknown item", () => {
		expect(playmatUrls("uni:not_a_playmat")).toEqual(BASE);
	});

	it("uses the base sheets for an item from another slot", () => {
		expect(playmatUrls("uni:card_back_stars")).toEqual(BASE);
	});

	it("derives the mobile sheet from the equipped playmat's desktop sheet", () => {
		expect(playmatUrls("uni:playmat_dusk")).toEqual({
			desktop: "/assets/playmat/dusk.png",
			mobile: "/assets/playmat/dusk_mobile.png"
		});
	});
});

describe("PLAYMAT_POSTER_WIDTH", () => {
	it("stretches the sheet until its felt fills the poster box", () => {
		const felt = DESKTOP_MAT_SHEET.feltUvRect;
		const expected = 100 / (felt.right - felt.left);

		expect(parseFloat(PLAYMAT_POSTER_WIDTH)).toBeCloseTo(expected, 1);
		expect(PLAYMAT_POSTER_WIDTH).toMatch(/%$/);
	});

	it("nudges the sheet so the felt's own centre lands on the box centre", () => {
		const felt = DESKTOP_MAT_SHEET.feltUvRect;
		const expected = (0.5 - (felt.left + felt.right) / 2) * 100;

		expect(parseFloat(PLAYMAT_POSTER_SHIFT)).toBeCloseTo(expected, 1);
		expect(parseFloat(PLAYMAT_POSTER_SHIFT)).toBeLessThan(0);
	});
});
