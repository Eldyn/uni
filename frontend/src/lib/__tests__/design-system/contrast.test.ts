// WCAG AA contrast for the text/surface token pairs the UI actually draws.
// The palette is the owner's call: this test pins the ratios the palette has
// today, it does not retune a colour. Pairs whose palette lands below 4.5 for
// body text sit in the `knownGaps` table with an explicit note and a 3:1 floor.
//
// Colour-only card meaning (WCAG 1.4.1): known gap, pending the owner's design
// decision. This test does not add card symbols.

import { describe, expect, it } from "vitest";
import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { contrastRatio } from "$lib/utils/contrast";

const AA_BODY = 4.5;
/** WCAG AA for large text and non-text boundaries. */
const AA_LARGE = 3;

const sheetText = readFileSync(resolve(__dirname, "../../../app.css"), "utf8");

/** Declarations of the base `:root` block (the dark, primary theme). */
function baseRoot(css: string): string {
	const start = css.search(/^:root \{/m);
	const end = css.indexOf("\n}", start);
	return css.slice(start, end);
}

/** Declarations of the `prefers-color-scheme: light` `:root` override. */
function lightRoot(css: string): string {
	const start = css.indexOf("@media (prefers-color-scheme: light) {");
	const end = css.indexOf("\n}", start);
	return css.slice(start, end);
}

function declarations(block: string): Map<string, string> {
	const found = new Map<string, string>();
	for (const match of block.matchAll(/--([a-z0-9-]+):\s*(#[0-9a-fA-F]{6});/g)) {
		found.set(match[1], match[2].toLowerCase());
	}
	return found;
}

const base = declarations(baseRoot(sheetText));
const light = declarations(lightRoot(sheetText));

/** A token value for the scheme, falling back to base when light omits it. */
function token(scheme: "dark" | "light", name: string): string {
	const value = scheme === "light" ? (light.get(name) ?? base.get(name)) : base.get(name);
	if (!value) throw new Error(`token --${name} is not declared in app.css`);
	return value;
}

type Pair = {
	text: string;
	surface: string;
	/** A component that draws this pair, so the table stays grounded. */
	where: string;
};

/**
 * Pairs that reach AA body contrast in both schemes.
 * Ratios at the time of writing are in the test names via the failure message.
 */
const bodyPairs: Pair[] = [
	{ text: "text", surface: "bg", where: "app root, ContextSidebar" },
	{ text: "text-h", surface: "bg", where: "TopBar, NavBar titles" },
	{ text: "text", surface: "surface", where: "WorkshopEdit controls" },
	{ text: "text-h", surface: "surface", where: "WorkshopEdit control text" },
	{ text: "text", surface: "surface-deep", where: "TileGrid, DeckEditor" },
	{ text: "text-h", surface: "surface-deep", where: "WorkshopEdit sections" },
	{ text: "text", surface: "code-bg", where: "PixelCheckbox, Slider" },
	{ text: "text-h", surface: "surface-violet", where: "DeckColourGrid" },
	{ text: "table-text", surface: "table", where: "GameHud, RaceStandings" },
	{ text: "table-text", surface: "table-chip", where: "GameHud chips" },
	{ text: "accent", surface: "bg", where: "NavBar active item" },
	{ text: "accent", surface: "surface-deep", where: "AvatarSection accents" },
	{ text: "gold", surface: "bg", where: "LobbyScreen gold text" },
	{ text: "gold", surface: "surface-deep", where: "WorkshopBadge draft" },
	{ text: "danger", surface: "bg", where: "TopBar error text" }
];

/**
 * Real pairs whose palette is below AA body contrast in at least one scheme.
 * Kept at the 3:1 floor so a regression is caught; the AA gap is reported to
 * the owner, not fixed here.
 */
const knownGaps: (Pair & { note: string })[] = [
	{
		text: "danger",
		surface: "surface-deep",
		where: "WorkshopBadge blocked, WorkshopEdit inline error",
		note: "4.29:1 dark — below 4.5 body AA on small notched badges"
	},
	{
		text: "success",
		surface: "surface-deep",
		where: "WorkshopBadge published",
		note: "4.06:1 light — below 4.5 body AA"
	},
	{
		text: "success",
		surface: "bg",
		where: "LobbyScreen status text",
		note: "4.47:1 light — below 4.5 body AA"
	},
	{
		text: "accent",
		surface: "surface",
		where: "panels with accent text",
		note: "4.42:1 light — below 4.5 body AA"
	},
	{
		text: "accent",
		surface: "surface-violet",
		where: "FeaturedBanner, DeckColourGrid",
		note: "4.31:1 light — below 4.5 body AA"
	},
	{
		text: "danger",
		surface: "surface",
		where: "WorkshopPanel danger title",
		note: "3.61:1 dark — below 4.5 body AA"
	},
	{
		text: "success",
		surface: "surface",
		where: "WorkshopPanel success title",
		note: "3.80:1 light — below 4.5 body AA"
	}
];

/** The ratio and a readable pair label, for the assertion message. */
function ratioOf(pair: Pair, scheme: "dark" | "light"): number {
	return contrastRatio(token(scheme, pair.text), token(scheme, pair.surface));
}

function label(pair: Pair, scheme: "dark" | "light"): string {
	const ratio = ratioOf(pair, scheme).toFixed(2);
	return `${scheme}: --${pair.text} on --${pair.surface} = ${ratio}:1 (${pair.where})`;
}

describe("theme tokens", () => {
	it("declares the surface and text tokens the pairs need", () => {
		for (const name of ["text", "text-h", "bg", "surface", "surface-deep", "surface-violet"]) {
			expect(base.has(name), `--${name} missing from :root`).toBe(true);
		}
	});

	it("overrides the core text and surface tokens for the light scheme", () => {
		for (const name of ["text", "text-h", "bg", "surface", "surface-deep"]) {
			expect(light.has(name), `--${name} missing from the light override`).toBe(true);
		}
	});

	it("leaves the play table dark in both schemes", () => {
		expect(light.has("table")).toBe(false);
		expect(light.has("table-text")).toBe(false);
	});
});

describe("text pairs meet WCAG AA body contrast", () => {
	it.each(bodyPairs)("$text on $surface ($where)", (pair) => {
		for (const scheme of ["dark", "light"] as const) {
			expect(ratioOf(pair, scheme), label(pair, scheme)).toBeGreaterThanOrEqual(AA_BODY);
		}
	});
});

describe("known AA gaps stay above the large-text floor", () => {
	it.each(knownGaps)("$text on $surface stays >= 3:1 ($note)", (pair) => {
		for (const scheme of ["dark", "light"] as const) {
			expect(ratioOf(pair, scheme), label(pair, scheme)).toBeGreaterThanOrEqual(AA_LARGE);
		}
	});
});
