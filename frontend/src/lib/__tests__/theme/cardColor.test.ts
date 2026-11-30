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

/**
 * The dark fill of every token before the theme resolver, written out as
 * literals so no edit to `palette.ts` can move both sides together. The one
 * deliberate change: `white` went from `#ffffff` to `#aaaaaa` (owner: never
 * pure white), and so does the unknown-token fallback that used to be white.
 */
const LEGACY_DARK_FILL: Record<string, string> = {
	red: "#bd3130",
	green: "#4aab42",
	blue: "#0470dd",
	yellow: "#f2cc47",
	white: "#aaaaaa",
	black: "#1f1b18"
};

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

	it("agrees with the independent legacy fills for every token in the dark scheme", () => {
		for (const [token, hex] of Object.entries(LEGACY_DARK_FILL)) {
			expect(cardColorFor(token, "dark"), token).toBe(hex);
		}
		expect(Object.keys(CARD_COLOR_MAP).sort()).toEqual(Object.keys(LEGACY_DARK_FILL).sort());
	});

	it("does not read the prototype for a token such as constructor", () => {
		for (const token of ["constructor", "toString", "__proto__", "hasOwnProperty"]) {
			expect(cardColorFor(token, "dark"), token).toBe("#aaaaaa");
			expect(cardColorFor(token, "light"), token).toBe("#e0e0e0");
		}
	});
});
