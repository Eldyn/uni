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
import {
	HOME_BACKGROUND_BASE_CSS,
	HOME_BACKGROUND_HINT_CSS,
	HOME_BACKGROUND_MID_CSS
} from "$lib/shaders/homePalette";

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
	for (const match of block.matchAll(/--([a-z0-9-]+):\s*#([0-9a-fA-F]{6}|[0-9a-fA-F]{3});/g)) {
		const hex = match[2].toLowerCase();
		const full = hex.length === 3 ? [...hex].map((c) => c + c).join("") : hex;
		found.set(match[1], `#${full}`);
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
	{ text: "danger", surface: "bg", where: "TopBar error text" },
	{ text: "text-muted", surface: "bg", where: "NavBar version, START disabled letters" },
	{ text: "text-muted", surface: "surface", where: "StatsScreen empty and rank cells" },
	{ text: "text-muted", surface: "surface-deep", where: "StatsScreen panel" },
	{ text: "text-muted", surface: "surface-2", where: "StatsScreen hovered row" },
	{ text: "text-muted", surface: "surface-violet", where: "StatsScreen own row" },
	{ text: "rank-silver", surface: "surface", where: "GameEndPopup, StatsScreen rank" },
	{ text: "rank-bronze", surface: "surface", where: "GameEndPopup, StatsScreen rank" },
	{ text: "rank-silver", surface: "surface-deep", where: "StatsScreen panel rank" },
	{ text: "rank-bronze", surface: "surface-deep", where: "StatsScreen panel rank" },
	{ text: "rank-silver", surface: "surface-2", where: "StatsScreen hovered rank" },
	{ text: "rank-bronze", surface: "surface-2", where: "StatsScreen hovered rank" },
	{ text: "rank-silver", surface: "surface-violet", where: "StatsScreen own rank" },
	{ text: "rank-bronze", surface: "surface-violet", where: "StatsScreen own rank" },
	{ text: "text-on-fill", surface: "accent", where: "accent buttons, badges, skip link" },
	{ text: "text-on-fill", surface: "accent-violet", where: "HUD spectating badge" },
	{ text: "text-on-fill", surface: "danger", where: "HUD exit, danger buttons, unread badge" },
	{ text: "glossary-tag-action-text", surface: "glossary-tag-action", where: "glossary pill" },
	{ text: "glossary-tag-flow-text", surface: "glossary-tag-flow", where: "glossary pill" },
	{ text: "glossary-tag-rule-text", surface: "glossary-tag-rule", where: "glossary pill" },
	{ text: "glossary-tag-pile-text", surface: "glossary-tag-pile", where: "glossary pill" }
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

	it("re-points the play table and its text for the light scheme", () => {
		for (const name of ["table", "table-chip", "table-text"]) {
			expect(light.has(name), `--${name} missing from the light override`).toBe(true);
			expect(light.get(name)).not.toBe(base.get(name));
		}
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

/**
 * Light fills a notched `--border` is drawn against. `--table` is a light mat
 * in this scheme, so the light border must clear it too.
 */
const lightBorderSurfaces = [
	"bg",
	"surface",
	"surface-deep",
	"surface-violet",
	"surface-2",
	"code-bg",
	"table"
];

describe("light --border stays visible as a non-text boundary", () => {
	it.each(lightBorderSurfaces)("--border on --%s is >= 3:1 in light", (surface) => {
		const ratio = contrastRatio(token("light", "border"), token("light", surface));
		expect(ratio, `light: --border on --${surface} = ${ratio.toFixed(2)}:1`).toBeGreaterThanOrEqual(
			AA_LARGE
		);
	});
});

/**
 * The dark notched border is a decorative hairline (1.0-1.4:1), not a
 * boundary that identifies a component: the fill and the text do that. Raising
 * it to 3:1 would turn every dark frame mid-grey, so this pins the policy
 * instead of the AA floor. Widening the range is a palette change, not a fix.
 */
const darkBorderSurfaces = [
	"bg",
	"surface",
	"surface-deep",
	"surface-violet",
	"surface-2",
	"code-bg",
	"table",
	"table-chip"
];

describe("dark --border stays a documented decorative hairline", () => {
	it.each(darkBorderSurfaces)("--border on --%s separates but stays subtle", (surface) => {
		const ratio = contrastRatio(token("dark", "border"), token("dark", surface));
		expect(ratio, `dark: --border on --${surface} = ${ratio.toFixed(2)}:1`).toBeGreaterThan(1);
		expect(
			ratio,
			`dark: --border on --${surface} = ${ratio.toFixed(2)}:1 is a 3:1 edge, ` +
				"which a dark hairline is not meant to be"
		).toBeLessThan(AA_LARGE);
	});
});

/**
 * The hero scrim is light-only: in dark the art is already dark and the copy
 * sits straight on it. Both cases are computed from the tokens and from the
 * home shader palette, so a palette or scrim change moves the ratios.
 */
describe("hero copy stays readable over the home shader", () => {
	const mainSheet = readFileSync(resolve(__dirname, "../../components/MainScreen.svelte"), "utf8");
	const scrimDeclaration = mainSheet.match(
		/@media \(prefers-color-scheme: light\)[\s\S]*?\.hero-scrim \{[^}]*?var\(--bg\) (\d+)%/
	);
	const scrimOpacity = Number(scrimDeclaration?.[1] ?? 0) / 100;
	const backdrops = {
		base: HOME_BACKGROUND_BASE_CSS,
		mid: HOME_BACKGROUND_MID_CSS,
		hint: HOME_BACKGROUND_HINT_CSS
	};

	/** The scrim is `--bg` at scrimOpacity over the backdrop, like color-mix. */
	function scrimOver(bgHex: string, backdropHex: string, opacity: number): string {
		const channel = (hex: string, at: number) => parseInt(hex.slice(at, at + 2), 16);
		return `#${[1, 3, 5]
			.map((at) =>
				Math.round(channel(bgHex, at) * opacity + channel(backdropHex, at) * (1 - opacity))
					.toString(16)
					.padStart(2, "0")
			)
			.join("")}`;
	}

	it("scopes the scrim to the light scheme", () => {
		expect(scrimDeclaration, "MainScreen should paint .hero-scrim only in light").not.toBeNull();
		expect(scrimOpacity).toBeGreaterThan(0);
	});

	it.each(Object.keys(backdrops) as (keyof typeof backdrops)[])(
		"light --text on the scrim over the %s backdrop",
		(backdrop) => {
			const surface = scrimOver(token("light", "bg"), backdrops[backdrop], scrimOpacity);
			const ratio = contrastRatio(token("light", "text"), surface);
			expect(
				ratio,
				`light text on scrim over ${backdrop}: ${ratio.toFixed(2)}:1`
			).toBeGreaterThanOrEqual(AA_BODY);
		}
	);

	it.each(Object.keys(backdrops) as (keyof typeof backdrops)[])(
		"dark --text straight on the %s backdrop",
		(backdrop) => {
			const ratio = contrastRatio(token("dark", "text"), backdrops[backdrop]);
			expect(ratio, `dark text on ${backdrop}: ${ratio.toFixed(2)}:1`).toBeGreaterThanOrEqual(
				AA_BODY
			);
		}
	);
});

describe("the contrast floor can fail", () => {
	it("rejects the old light border colour on --bg", () => {
		const oldBorder = "#d8d3c8";
		expect(contrastRatio(oldBorder, token("light", "bg"))).toBeLessThan(AA_LARGE);
	});
});

describe("pixel shadow stays a dark shadow", () => {
	it("is not overridden to a light colour in light mode", () => {
		const override = lightRoot(sheetText).match(/--pixel-shadow:\s*rgba\((\d+), (\d+), (\d+),/);
		expect(override, "light --pixel-shadow should be a softened dark rgba").not.toBeNull();
		for (const channel of override!.slice(1, 4)) expect(Number(channel)).toBeLessThan(64);
	});
});
