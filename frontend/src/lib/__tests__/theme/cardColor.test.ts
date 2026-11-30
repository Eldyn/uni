/**
 * The card palette's theme hook. Suits keep their hexes in both schemes until
 * the owner supplies the light ones; only the generic body follows the theme.
 */

import { describe, expect, it } from "vitest";
import {
	CARD_COLOR_MAP,
	CARD_PALETTE,
	LIGHT_CARD_COLORS,
	NEUTRAL_CARD_COLORS,
	cardColorFor
} from "$lib/palette";

const SUITS = ["red", "green", "blue", "yellow"] as const;

describe("cardColorFor", () => {
	it("keeps every suit hex identical in both schemes", () => {
		for (const suit of SUITS) {
			expect(cardColorFor(suit, "dark")).toBe(CARD_PALETTE[suit].base);
			expect(cardColorFor(suit, "light")).toBe(CARD_PALETTE[suit].base);
		}
	});

	it("has no light suit hexes yet, and says so with an empty hook", () => {
		expect(LIGHT_CARD_COLORS).toEqual({});
	});

	it("gives the generic card body a light-mode grey, not pure white", () => {
		expect(cardColorFor("white", "light")).toBe("#e0e0e0");
		expect(cardColorFor("white", "light")).not.toBe("#ffffff");
	});

	it("gives the generic card body the dark-mode grey, not pure white", () => {
		expect(cardColorFor("white", "dark")).toBe("#aaaaaa");
		expect(cardColorFor("white", "dark")).not.toBe("#ffffff");
	});

	it("falls back to the scheme's generic body for an unknown token", () => {
		expect(cardColorFor("nonsense", "light")).toBe("#e0e0e0");
		expect(cardColorFor(undefined, "dark")).toBe("#aaaaaa");
	});

	it("keeps the deck back dark in both schemes", () => {
		expect(cardColorFor("black", "dark")).toBe(NEUTRAL_CARD_COLORS.black);
		expect(cardColorFor("black", "light")).toBe(NEUTRAL_CARD_COLORS.black);
	});

	it("agrees with the legacy map for every token in the dark scheme", () => {
		for (const token of Object.keys(CARD_COLOR_MAP)) {
			expect(cardColorFor(token, "dark")).toBe(CARD_COLOR_MAP[token]);
		}
	});
});
