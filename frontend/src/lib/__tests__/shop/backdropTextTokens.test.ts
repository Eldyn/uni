// Text drawn straight on the Shop and My Collection backdrop uses the
// --backdrop-* tokens. The backdrop is dark in both colour schemes, so the
// tokens live in :root only and every one keeps WCAG AA body contrast (4.5:1)
// against both backdrop colours. Text on a card or panel keeps the scheme
// tokens, so these tests pin only the text that sits on the backdrop.

import { describe, expect, it } from "vitest";
import appCss from "../../../app.css?raw";
import { DARK_SCENE_THEME, LIGHT_SCENE_THEME } from "$lib/theme";
import { contrastRatio, relativeLuminance } from "$lib/utils/contrast";
import { RARITIES } from "$lib/avatar/types";
import { RARITY_COLOURS, rarityLabelColour } from "$lib/shop/rarity";
import {
	HOME_BACKGROUND_BASE_HEX,
	HOME_BACKGROUND_HINT_HEX,
	hexToCss
} from "$lib/shaders/homePalette";
import shelfRowSource from "../../components/shop/ShelfRow.svelte?raw";
import feedGridSource from "../../components/shop/FeedGrid.svelte?raw";
import shopFiltersSource from "../../components/shop/ShopFilters.svelte?raw";
import itemViewSource from "../../components/shop/ItemView.svelte?raw";
import paletteViewSource from "../../components/shop/PaletteView.svelte?raw";
import typeSectionSource from "../../components/collection/TypeSection.svelte?raw";
import paletteSectionSource from "../../components/collection/PaletteSection.svelte?raw";
import avatarSectionSource from "../../components/collection/AvatarSection.svelte?raw";

const BACKDROP_TOKENS = [
	"--backdrop-text-h",
	"--backdrop-text",
	"--backdrop-accent",
	"--backdrop-danger"
] as const;
const BACKDROP_COLOURS = [hexToCss(HOME_BACKGROUND_BASE_HEX), hexToCss(HOME_BACKGROUND_HINT_HEX)];
const BODY_TEXT_MIN_CONTRAST = 4.5;

function escapeRegExp(text: string): string {
	return text.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
}

/** The body of the first top-level `:root { ... }` block of app.css. */
function rootBlock(css: string): string {
	const start = css.search(/^:root \{/m);
	const end = css.indexOf("\n}", start);
	return css.slice(start, end);
}

/** The body of the `@media (prefers-color-scheme: light)` :root override. */
function lightRootBlock(css: string): string {
	const start = css.indexOf("@media (prefers-color-scheme: light) {");
	const end = css.indexOf("\n}", start);
	return css.slice(start, end);
}

function tokenValue(block: string, token: string): string | null {
	const match = block.match(new RegExp(`${escapeRegExp(token)}:\\s*(#[0-9a-fA-F]{6});`));
	return match ? match[1] : null;
}

/** The declarations of every rule whose selector list holds `selector`. */
function cssRule(source: string, selector: string): string {
	const style = source.slice(source.indexOf("<style"));
	const pattern = new RegExp(
		`(?:^|[\\s,}])${escapeRegExp(selector)}(?:\\s*,[^{]*)?\\s*\\{([^}]*)\\}`
	);
	const bodies = [...style.matchAll(new RegExp(pattern, "g"))].map((match) => match[1]);
	if (bodies.length === 0) throw new Error(`rule not found: ${selector}`);
	return bodies.join("\n");
}

describe("contrast helper", () => {
	it("gives black and white their WCAG luminance", () => {
		expect(relativeLuminance("#000000")).toBe(0);
		expect(relativeLuminance("#ffffff")).toBeCloseTo(1, 10);
	});

	it("gives 21:1 for black on white in either order", () => {
		expect(contrastRatio("#000000", "#ffffff")).toBeCloseTo(21, 10);
		expect(contrastRatio("#ffffff", "#000000")).toBeCloseTo(21, 10);
	});

	it("matches a known ratio", () => {
		expect(contrastRatio("#777777", "#ffffff")).toBeCloseTo(4.48, 2);
	});

	it("rejects a value that is not #rrggbb", () => {
		expect(() => relativeLuminance("#fff")).toThrow();
	});
});

describe("backdrop text tokens", () => {
	/* The two field tones the backdrop paints behind text: the base and the
	   mid glow. The hint is the ripple ink — an animated, dithered ring that
	   crosses the field like moving scenery, so it is not a text backdrop and
	   is not measured here. */
	const SCHEME_FIELD = {
		dark: [hexToCss(HOME_BACKGROUND_BASE_HEX), hexToCss(0x1c2335)],
		light: [hexToCss(0xf4f2ec), hexToCss(0xe9e6dc)]
	} as const;

	it.each(BACKDROP_TOKENS)("declares %s in both schemes, as a hex colour", (token) => {
		expect(tokenValue(rootBlock(appCss), token)).not.toBeNull();
		expect(tokenValue(lightRootBlock(appCss), token)).not.toBeNull();
		const declarations = appCss.match(new RegExp(`${escapeRegExp(token)}:`, "g")) ?? [];
		expect(declarations).toHaveLength(2);
	});

	it.each(BACKDROP_TOKENS)("keeps %s at 4.5:1 or more on the dark field", (token) => {
		const value = tokenValue(rootBlock(appCss), token)!;
		for (const backdrop of SCHEME_FIELD.dark) {
			expect(contrastRatio(value, backdrop)).toBeGreaterThanOrEqual(BODY_TEXT_MIN_CONTRAST);
		}
	});

	it.each(BACKDROP_TOKENS)("keeps %s at 4.5:1 or more on the light field", (token) => {
		const value = tokenValue(lightRootBlock(appCss), token)!;
		for (const backdrop of SCHEME_FIELD.light) {
			expect(contrastRatio(value, backdrop)).toBeGreaterThanOrEqual(BODY_TEXT_MIN_CONTRAST);
		}
	});
});

describe("light ripple ink", () => {
	/* The ripple draws the ink tone straight over copy where it crosses it, so
	   the worst case for any light copy token is the ink, not the field. */
	const inkCss = hexToCss(LIGHT_SCENE_THEME.homeInk);
	const lightBlock = lightRootBlock(appCss);

	it.each(["--text", "--text-muted", ...BACKDROP_TOKENS])(
		"keeps %s at 4.5:1 or more on the full ink",
		(token) => {
			const value = tokenValue(lightBlock, token);
			expect(value, `${token} in the light block`).not.toBeNull();
			expect(contrastRatio(value!, inkCss)).toBeGreaterThanOrEqual(BODY_TEXT_MIN_CONTRAST);
		}
	);

	it("is still a visible ring on the light field", () => {
		expect(contrastRatio(inkCss, hexToCss(LIGHT_SCENE_THEME.homeBase))).toBeGreaterThan(1.1);
	});

	it("leaves the dark ink as the dark hint", () => {
		expect(DARK_SCENE_THEME.homeInk).toBe(DARK_SCENE_THEME.homeHint);
	});
});

describe("text on the backdrop uses the backdrop tokens", () => {
	const onBackdrop: { name: string; source: string; selector: string; token: string }[] = [
		{
			name: "ShelfRow",
			source: shelfRowSource,
			selector: ".shelf-title",
			token: "--backdrop-text-h"
		},
		{
			name: "FeedGrid",
			source: feedGridSource,
			selector: ".feed-title",
			token: "--backdrop-text-h"
		},
		{ name: "FeedGrid", source: feedGridSource, selector: ".feed-empty", token: "--backdrop-text" },
		{
			name: "ShopFilters",
			source: shopFiltersSource,
			selector: ".shop-filter-label",
			token: "--backdrop-text"
		},
		{
			name: "ItemView",
			source: itemViewSource,
			selector: ".view-close",
			token: "--backdrop-accent"
		},
		{
			name: "ItemView",
			source: itemViewSource,
			selector: ".view-name",
			token: "--backdrop-text-h"
		},
		{ name: "ItemView", source: itemViewSource, selector: ".view-mods", token: "--backdrop-text" },
		{ name: "ItemView", source: itemViewSource, selector: ".mod-icon", token: "--backdrop-accent" },
		{
			name: "PaletteView",
			source: paletteViewSource,
			selector: ".view-close",
			token: "--backdrop-accent"
		},
		{
			name: "PaletteView",
			source: paletteViewSource,
			selector: ".view-name",
			token: "--backdrop-text-h"
		},
		{
			name: "PaletteView",
			source: paletteViewSource,
			selector: ".swatch-names",
			token: "--backdrop-text"
		},
		{
			name: "TypeSection",
			source: typeSectionSource,
			selector: ".collection-heading",
			token: "--backdrop-text-h"
		},
		{
			name: "TypeSection",
			source: typeSectionSource,
			selector: ".type-section-empty",
			token: "--backdrop-text"
		},
		{
			name: "PaletteSection",
			source: paletteSectionSource,
			selector: ".collection-heading",
			token: "--backdrop-text-h"
		},
		{
			name: "AvatarSection",
			source: avatarSectionSource,
			selector: ".avatar-guest",
			token: "--backdrop-text"
		},
		{
			name: "AvatarSection",
			source: avatarSectionSource,
			selector: ".collection-heading",
			token: "--backdrop-text-h"
		},
		{
			name: "AvatarSection",
			source: avatarSectionSource,
			selector: ".slot-blocked",
			token: "--backdrop-text"
		},
		{
			name: "AvatarSection",
			source: avatarSectionSource,
			selector: ".slot-error",
			token: "--backdrop-danger"
		}
	];

	it.each(onBackdrop)("$name $selector uses $token", ({ source, selector, token }) => {
		expect(cssRule(source, selector)).toMatch(
			new RegExp(`(?:^|\\s)color:\\s*var\\(${escapeRegExp(token)}\\)`)
		);
	});

	it("draws a basic rarity label in the backdrop text colour", () => {
		expect(rarityLabelColour("basic", "var(--backdrop-text)")).toBe("var(--backdrop-text)");
		expect(rarityLabelColour("basic")).toBe("var(--text)");
		expect(itemViewSource).toContain('rarityLabelColour(item.rarity, "var(--backdrop-text)")');
		expect(paletteViewSource).toContain('rarityLabelColour(rarity, "var(--backdrop-text)")');
	});

	it.each(RARITIES.filter((rarity) => rarity !== "basic"))(
		"keeps the %s rarity label at 4.5:1 or more on both backdrop colours",
		(rarity) => {
			for (const backdrop of BACKDROP_COLOURS) {
				expect(contrastRatio(RARITY_COLOURS[rarity], backdrop)).toBeGreaterThanOrEqual(
					BODY_TEXT_MIN_CONTRAST
				);
			}
		}
	);

	it("keeps text on cards and panels on the scheme tokens", () => {
		expect(cssRule(typeSectionSource, ".owned-empty-text")).toMatch(/color:\s*var\(--text\)/);
		expect(cssRule(paletteSectionSource, ".owned-empty-text")).toMatch(/color:\s*var\(--text\)/);
		expect(cssRule(avatarSectionSource, ".slot-row-name")).toMatch(/color:\s*var\(--text-h\)/);
	});
});
