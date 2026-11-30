/**
 * The single theme resolver behind the 3D scene, the shop backdrop, the dust
 * and glint uniforms and the card neutrals. The dark entry must stay the
 * values the scene shipped with, apart from the generic card body that the
 * owner moved off pure white: this file pins them as literals.
 */

import { describe, expect, it } from "vitest";
import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { contrastRatio, relativeLuminance } from "$lib/utils/contrast";
import {
	HOME_BACKGROUND_BASE_HEX,
	HOME_BACKGROUND_HINT_HEX,
	HOME_BACKGROUND_MID_HEX
} from "$lib/shaders/homePalette";
import {
	DARK_SCENE_THEME,
	LIGHT_SCENE_THEME,
	LIGHT_SCHEME_QUERY,
	sceneTheme,
	schemeFromMatches
} from "$lib/theme";

const sheetText = readFileSync(resolve(__dirname, "../../../app.css"), "utf8");

/** The text of the `:root` block, and of the light override. */
function rootText(css: string): string {
	const start = css.search(/^:root \{/m);
	return css.slice(start, css.indexOf("\n}", start));
}
function lightText(css: string): string {
	const start = css.indexOf("@media (prefers-color-scheme: light) {");
	return css.slice(start, css.indexOf("\n}", start));
}

/** A play-surface token for one scheme, read from app.css so it cannot drift. */
function tableToken(css: string, scheme: "dark" | "light", name = "table"): string {
	const block = scheme === "light" ? lightText(css) : rootText(css);
	const match = new RegExp(`--${name}:\\s*(#[0-9a-fA-F]{6});`).exec(block);
	if (!match) throw new Error(`--${name} is not declared for ${scheme} in app.css`);
	return match[1].toLowerCase();
}

const SCHEMES = ["dark", "light"] as const;
/** WCAG AA body text: a card body is the largest text-bearing surface. */
const AA_BODY = 4.5;
/** WCAG AA non-text contrast, the floor for a boundary and a particle. */
const AA_NON_TEXT = 3;

describe("schemeFromMatches", () => {
	it("reads the matches flag of the light media query", () => {
		expect(schemeFromMatches(true)).toBe("light");
		expect(schemeFromMatches(false)).toBe("dark");
	});
});

describe("the media query", () => {
	it("is the same signal app.css switches its light block on", () => {
		expect(LIGHT_SCHEME_QUERY).toBe("(prefers-color-scheme: light)");
		expect(sheetText).toContain("@media (prefers-color-scheme: light)");
	});
});

describe("sceneTheme", () => {
	it("returns the dark entry for the page's dark scheme, unchanged", () => {
		const dark = sceneTheme("dark");
		expect(dark).toEqual(DARK_SCENE_THEME);
		expect(dark.homeBase).toBe(HOME_BACKGROUND_BASE_HEX);
		expect(dark.homeMid).toBe(HOME_BACKGROUND_MID_HEX);
		expect(dark.homeHint).toBe(HOME_BACKGROUND_HINT_HEX);
	});

	it("keeps every dark shader value the one the scene shipped with", () => {
		expect(DARK_SCENE_THEME.homeBase).toBe(0x16171d);
		expect(DARK_SCENE_THEME.homeMid).toBe(0x1c2335);
		expect(DARK_SCENE_THEME.homeHint).toBe(0x2c354d);
		expect(DARK_SCENE_THEME.dustColor).toBe(0x9aa0a6);
		expect(DARK_SCENE_THEME.glintStrength).toBe(0.85);
		expect(DARK_SCENE_THEME.neutral).toBe("#ffffff");
		expect(DARK_SCENE_THEME.targetHighlight).toBe("#ffffff");
		// The one deliberate dark change: the generic card body, never pure white.
		expect(DARK_SCENE_THEME.cardWhite).toBe("#aaaaaa");
	});

	it("returns the light entry for the light scheme", () => {
		const light = sceneTheme("light");
		expect(light).toEqual(LIGHT_SCENE_THEME);
		expect(light.homeBase).toBe(0xf4f2ec);
		// The owner's candidate for the backdrop blue, recorded, not a suit hex.
		expect(light.homeHint).toBe(0x1790df);
		expect(light.cardWhite).toBe("#e0e0e0");
		expect(light.neutral).toBe("#e0e0e0");
	});

	it("puts a light page under the light scheme and a dark one under dark", () => {
		expect(relativeLuminance(css(LIGHT_SCENE_THEME.homeBase))).toBeGreaterThan(0.8);
		expect(relativeLuminance(css(DARK_SCENE_THEME.homeBase))).toBeLessThan(0.02);
		expect(
			contrastRatio(css(LIGHT_SCENE_THEME.homeBase), css(DARK_SCENE_THEME.homeBase))
		).toBeGreaterThan(10);
	});

	it("never asks for a pure-white card body, and keeps it visibly grey", () => {
		for (const scheme of SCHEMES) {
			const body = sceneTheme(scheme).cardWhite;
			expect(body).not.toBe("#ffffff");
			// A near-white such as #fefefe would pass a literal check and still glare.
			expect(relativeLuminance(body), `card body, ${scheme}`).toBeLessThan(0.85);
			expect(relativeLuminance(body), `card body, ${scheme}`).toBeGreaterThan(0.3);
		}
	});

	it("keeps the ripple ink between the field and the hint", () => {
		expect(LIGHT_SCENE_THEME.homeInk).not.toBe(LIGHT_SCENE_THEME.homeHint);
		expect(relativeLuminance(css(LIGHT_SCENE_THEME.homeInk))).toBeLessThan(
			relativeLuminance(css(LIGHT_SCENE_THEME.homeBase))
		);
		expect(relativeLuminance(css(LIGHT_SCENE_THEME.homeInk))).toBeGreaterThan(
			relativeLuminance(css(LIGHT_SCENE_THEME.homeHint))
		);
	});
});

describe("the play table follows the scheme", () => {
	it("is dark in dark and light in light", () => {
		expect(tableToken(sheetText, "dark")).toBe("#1b1d22");
		expect(tableToken(sheetText, "dark", "table-chip")).toBe("#2e3138");
		expect(tableToken(sheetText, "dark", "table-text")).toBe("#f3f4f6");
		expect(relativeLuminance(tableToken(sheetText, "light"))).toBeGreaterThan(0.5);
		expect(relativeLuminance(tableToken(sheetText, "light", "table-text"))).toBeLessThan(0.05);
	});

	it("keeps the table text at body contrast on the table and the chip", () => {
		for (const scheme of SCHEMES) {
			const text = tableToken(sheetText, scheme, "table-text");
			for (const surface of ["table", "table-chip"]) {
				expect(
					contrastRatio(text, tableToken(sheetText, scheme, surface)),
					`table text on ${surface}, ${scheme}`
				).toBeGreaterThanOrEqual(AA_BODY);
			}
		}
	});
});

describe("contrast against the table", () => {
	/** A card body against a mat of the other pole stays a distinct shape. */
	const MIN_BODY_SEPARATION: Record<"dark" | "light", number> = { dark: AA_BODY, light: 1.15 };

	it("keeps the card body apart from the table in both schemes", () => {
		for (const scheme of SCHEMES) {
			expect(
				contrastRatio(sceneTheme(scheme).cardWhite, tableToken(sheetText, scheme)),
				`card body on the table, ${scheme}`
			).toBeGreaterThanOrEqual(MIN_BODY_SEPARATION[scheme]);
		}
	});

	it("keeps the 3D neutral apart from the table in both schemes", () => {
		for (const scheme of SCHEMES) {
			expect(
				contrastRatio(sceneTheme(scheme).neutral, tableToken(sheetText, scheme)),
				`avatar/seat neutral on the table, ${scheme}`
			).toBeGreaterThanOrEqual(MIN_BODY_SEPARATION[scheme]);
		}
	});

	it("keeps the target highlight at 3:1 or more on the table", () => {
		for (const scheme of SCHEMES) {
			expect(
				contrastRatio(sceneTheme(scheme).targetHighlight, tableToken(sheetText, scheme)),
				`target highlight on the table, ${scheme}`
			).toBeGreaterThanOrEqual(AA_NON_TEXT);
		}
	});

	it("keeps the dust motes visible without glowing, on each scheme's own table", () => {
		for (const scheme of SCHEMES) {
			const ratio = contrastRatio(css(sceneTheme(scheme).dustColor), tableToken(sheetText, scheme));
			expect(ratio, `dust on the table, ${scheme}`).toBeGreaterThanOrEqual(AA_NON_TEXT);
			expect(ratio, `dust on the table, ${scheme}`).toBeLessThan(10);
		}
	});

	it("dims the glint on the light scene and keeps the dark one as it was", () => {
		expect(sceneTheme("dark").glintStrength).toBe(0.85);
		expect(sceneTheme("light").glintStrength).toBeLessThan(DARK_SCENE_THEME.glintStrength);
	});
});

/** A 0xRRGGBB number as the `#rrggbb` string the contrast helper reads. */
function css(hex: number): string {
	return `#${hex.toString(16).padStart(6, "0")}`;
}
