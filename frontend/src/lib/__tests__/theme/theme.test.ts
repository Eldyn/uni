/**
 * The single theme resolver behind the 3D scene, the shop backdrop, the dust
 * and glint uniforms and the card neutrals. The dark entry must stay exactly
 * the values the scene shipped with: this file pins them.
 */

import { describe, expect, it } from "vitest";
import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { contrastRatio } from "$lib/utils/contrast";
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

/** The play surface token, read from `:root` so the check cannot drift. */
function tableToken(css: string): string {
	const match = /--table:\s*(#[0-9a-fA-F]{6});/.exec(css);
	if (!match) throw new Error("--table is not declared in app.css");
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
		expect(DARK_SCENE_THEME.dustColor).toBe("#9aa0a6");
		expect(DARK_SCENE_THEME.glintStrength).toBe(0.85);
		expect(DARK_SCENE_THEME.neutral).toBe("#ffffff");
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

	it("lightens the page and never repeats the dark backdrop", () => {
		expect(
			contrastRatio(css(LIGHT_SCENE_THEME.homeBase), css(DARK_SCENE_THEME.homeBase))
		).toBeGreaterThan(10);
	});

	it("never asks for a pure-white card body in either scheme", () => {
		expect(DARK_SCENE_THEME.cardWhite).not.toBe("#ffffff");
		expect(LIGHT_SCENE_THEME.cardWhite).not.toBe("#ffffff");
	});
});

describe("contrast against the table", () => {
	const table = tableToken(sheetText);

	it("keeps the card body legible in both schemes", () => {
		for (const scheme of SCHEMES) {
			expect(
				contrastRatio(sceneTheme(scheme).cardWhite, table),
				`card body on the table, ${scheme}`
			).toBeGreaterThanOrEqual(AA_BODY);
		}
	});

	it("keeps the 3D neutral legible in both schemes", () => {
		for (const scheme of SCHEMES) {
			expect(
				contrastRatio(sceneTheme(scheme).neutral, table),
				`avatar/seat neutral on the table, ${scheme}`
			).toBeGreaterThanOrEqual(AA_BODY);
		}
	});

	it("keeps the dust motes visible without glowing", () => {
		for (const scheme of SCHEMES) {
			const ratio = contrastRatio(sceneTheme(scheme).dustColor, table);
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
