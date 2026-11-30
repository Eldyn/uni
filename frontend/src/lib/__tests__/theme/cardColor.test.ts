/**
 * The card palette: the friendly suit fills (the light scheme's four hexes,
 * also the colour-blind option) and the neutral body. The dark palette must
 * stay the shipped one whenever the option is off.
 */

import { describe, expect, it } from "vitest";
import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import {
	CARD_COLOR_MAP,
	CARD_PALETTE,
	LIGHT_CARD_COLORS,
	NEUTRAL_CARD_COLORS,
	cardColorFor,
	cardPaletteKey,
	usesFriendlySuits
} from "$lib/palette";
import { sceneTheme } from "$lib/theme";

const SUITS = ["red", "green", "blue", "yellow"] as const;

const sheetText = readFileSync(resolve(__dirname, "../../../app.css"), "utf8");

/** The body of the `[data-card-palette="friendly"]` rule. */
function friendlyBlock(css: string): string {
	const start = css.indexOf(':root[data-card-palette="friendly"]');
	if (start < 0) throw new Error("app.css has no colour-blind card block");
	const end = css.indexOf("\n}", start);
	return css.slice(start, end);
}

/** The body of the `prefers-color-scheme: light` `:root` override. */
function lightBlock(css: string): string {
	const start = css.indexOf("@media (prefers-color-scheme: light) {");
	const end = css.indexOf("\n}", start);
	return css.slice(start, end);
}

/** The owner's four light/colour-blind fills, written out independently. */
const FRIENDLY_FILLS: Record<(typeof SUITS)[number], string> = {
	red: "#ca4a49",
	green: "#79bd4c",
	blue: "#1790df",
	yellow: "#f6d55e"
};

/**
 * The dark fill of every token before the theme resolver. The one deliberate
 * change: `white` went from `#ffffff` to `#aaaaaa` (owner: never pure white),
 * and so does the unknown-token fallback that used to be white.
 */
const LEGACY_DARK_FILL: Record<string, string> = {
	red: "#bd3130",
	green: "#4aab42",
	blue: "#0470dd",
	yellow: "#f2cc47",
	white: "#aaaaaa",
	black: "#1f1b18"
};

describe("LIGHT_CARD_COLORS", () => {
	it("holds the owner's four fills", () => {
		expect(LIGHT_CARD_COLORS).toEqual(FRIENDLY_FILLS);
	});

	it("matches the light rung of every shipped suit pair", () => {
		for (const suit of SUITS) {
			expect(LIGHT_CARD_COLORS[suit], suit).toBe(CARD_PALETTE[suit].light);
		}
	});

	it("keeps the four suits distinguishable from each other", () => {
		for (const first of SUITS) {
			for (const second of SUITS) {
				if (first === second) continue;
				expect(LIGHT_CARD_COLORS[first], `${first}/${second}`).not.toBe(LIGHT_CARD_COLORS[second]);
			}
		}
	});
});

describe("cardPaletteKey", () => {
	it("names the palette a face bakes under", () => {
		expect(cardPaletteKey("dark")).toBe("dark");
		expect(cardPaletteKey("dark", true)).toBe("dark-friendly");
		expect(cardPaletteKey("light")).toBe("light");
		expect(cardPaletteKey("light", true)).toBe("light");
	});

	it("is the same key for light with and without the option", () => {
		expect(cardPaletteKey("light", true)).toBe(cardPaletteKey("light", false));
	});

	it("applies the friendly fills in the light scheme or with the option", () => {
		expect(usesFriendlySuits("light", false)).toBe(true);
		expect(usesFriendlySuits("dark", false)).toBe(false);
		expect(usesFriendlySuits("dark", true)).toBe(true);
	});
});

describe("cardColorFor", () => {
	it("draws the friendly suits in the light scheme", () => {
		for (const suit of SUITS) {
			expect(cardColorFor(suit, "light"), suit).toBe(FRIENDLY_FILLS[suit]);
		}
	});

	it("keeps the dark suits exactly as shipped while the option is off", () => {
		for (const [token, hex] of Object.entries(LEGACY_DARK_FILL)) {
			expect(cardColorFor(token, "dark", false), token).toBe(hex);
		}
	});

	it("forces the friendly suits in dark mode while the option is on", () => {
		for (const suit of SUITS) {
			expect(cardColorFor(suit, "dark", true), suit).toBe(FRIENDLY_FILLS[suit]);
		}
	});

	it("restores the shipped dark suits when the option is turned back off", () => {
		for (const suit of SUITS) {
			expect(cardColorFor(suit, "dark", true)).toBe(FRIENDLY_FILLS[suit]);
			expect(cardColorFor(suit, "dark", false)).toBe(LEGACY_DARK_FILL[suit]);
		}
	});

	it("keeps the neutral body a scheme colour, not a suit colour", () => {
		expect(cardColorFor("white", "light")).toBe("#e0e0e0");
		expect(cardColorFor("white", "light")).not.toBe("#ffffff");
		expect(cardColorFor("white", "dark")).toBe("#aaaaaa");
		// INFO: the option re-hues the suits only, never the generic body.
		expect(cardColorFor("white", "dark", true)).toBe("#aaaaaa");
	});

	it("keeps the deck back dark in every scheme and option", () => {
		for (const scheme of ["dark", "light"] as const) {
			for (const friendly of [false, true]) {
				expect(cardColorFor("black", scheme, friendly)).toBe(NEUTRAL_CARD_COLORS.black);
			}
		}
	});

	it("falls back to the scheme's generic body for an unknown token", () => {
		expect(cardColorFor("nonsense", "light")).toBe("#e0e0e0");
		expect(cardColorFor(undefined, "dark")).toBe("#aaaaaa");
		expect(cardColorFor(undefined, "dark", true)).toBe("#aaaaaa");
	});

	it("does not read the prototype for a token such as constructor", () => {
		for (const token of ["constructor", "toString", "__proto__", "hasOwnProperty"]) {
			expect(cardColorFor(token, "dark"), token).toBe("#aaaaaa");
			expect(cardColorFor(token, "light"), token).toBe("#e0e0e0");
			expect(cardColorFor(token, "dark", true), token).toBe("#aaaaaa");
		}
	});

	it("keeps the dark map in step with the token list", () => {
		expect(Object.keys(CARD_COLOR_MAP).sort()).toEqual(Object.keys(LEGACY_DARK_FILL).sort());
		expect(cardColorFor("white", "dark")).toBe(sceneTheme("dark").cardWhite);
	});
});

describe("the DOM card tokens", () => {
	it("carry the same four fills under the colour-blind marker", () => {
		const block = friendlyBlock(sheetText);
		for (const [suit, hex] of Object.entries(FRIENDLY_FILLS)) {
			expect(block, suit).toContain(`--${suit}Card: ${hex};`);
		}
	});

	it("carry them in the light scheme without the marker", () => {
		const block = lightBlock(sheetText);
		for (const [suit, hex] of Object.entries(FRIENDLY_FILLS)) {
			expect(block, suit).toContain(`--${suit}Card: ${hex};`);
		}
	});

	it("let the marker win in both schemes", () => {
		// INFO: the marker rule is outside the media block, after it, and its
		//  selector carries one more simple selector than `:root`, so it wins.
		expect(sheetText.indexOf(':root[data-card-palette="friendly"]')).toBeGreaterThan(
			sheetText.indexOf("@media (prefers-color-scheme: light)")
		);
	});
});
