/**
 * The game's four colours, in one place.
 *
 * Everything that says "red/green/blue/yellow" — card faces, the pick-a-colour
 * prompt, seat identity colours, the wild card's paint shader — reads from
 * here, so the palette can never drift between the DOM and the WebGL scene.
 * Each colour ships as a `base` plus a `light` shade: `base` is the fill, and
 * `light` is what a highlighted, lit or raised version of that same surface
 * uses. `app.css` mirrors these as `--redCard`/`--redCardLight` etc. for the
 * CSS side; keep the two in step.
 */

import { sceneTheme, type ColorScheme } from "$lib/theme";

export type CardColorName = "red" | "green" | "blue" | "yellow";

export interface CardColorPair {
	base: string;
	light: string;
}

export const CARD_PALETTE: Record<CardColorName, CardColorPair> = {
	red: { base: "#bd3130", light: "#ca4a49" },
	green: { base: "#4aab42", light: "#79bd4c" },
	blue: { base: "#0470dd", light: "#1790df" },
	yellow: { base: "#f2cc47", light: "#f6d55e" }
};

/** Neutral card faces — wilds are a grey, the deck back is near-black. */
export const NEUTRAL_CARD_COLORS = {
	// INFO: never pure #ffffff; a white card body glares on the page.
	white: "#aaaaaa",
	black: "#1f1b18"
} as const;

/**
 * The four suit fills of the light scheme, and the palette the colour-blind
 * option forces in dark mode too. One palette, not a per-type hue shift: a
 * symbol on the face art is the next step and needs art that does not exist
 * yet (see the CHANGELOG note).
 */
export const LIGHT_CARD_COLORS: Record<CardColorName, string> = {
	red: "#ca4a49",
	green: "#79bd4c",
	blue: "#1790df",
	yellow: "#f6d55e"
};

/**
 * Which card palette is drawn, for a face-atlas slot key. Light always draws
 * the friendly suits; dark draws them only with the option on.
 */
export type CardPaletteKey = "dark" | "light" | "dark-friendly";

export function cardPaletteKey(scheme: ColorScheme, colourBlindFriendly = false): CardPaletteKey {
	if (scheme === "light") return "light";
	return colourBlindFriendly ? "dark-friendly" : "dark";
}

/** True when the friendly suit fills apply: the light scheme, or the option. */
export function usesFriendlySuits(scheme: ColorScheme, colourBlindFriendly = false): boolean {
	return scheme === "light" || colourBlindFriendly;
}

/** Card `type` → fill colour, covering the neutral faces too. */
export const CARD_COLOR_MAP: Record<string, string> = {
	red: CARD_PALETTE.red.base,
	green: CARD_PALETTE.green.base,
	blue: CARD_PALETTE.blue.base,
	yellow: CARD_PALETTE.yellow.base,
	white: NEUTRAL_CARD_COLORS.white,
	black: NEUTRAL_CARD_COLORS.black
};

/** Least contrast ratio white may have on a card colour to be its glyph ink. */
export const GLYPH_MIN_CONTRAST = 3;

function relativeLuminance(hex: string): number {
	const channels = [1, 3, 5].map((start) => {
		const unit = parseInt(hex.slice(start, start + 2), 16) / 255;
		return unit <= 0.03928 ? unit / 12.92 : ((unit + 0.055) / 1.055) ** 2.4;
	});
	return 0.2126 * channels[0] + 0.7152 * channels[1] + 0.0722 * channels[2];
}

/** WCAG contrast ratio of white on `fillHex` (`#rrggbb`). */
export function whiteContrastOn(fillHex: string): number {
	return 1.05 / (relativeLuminance(fillHex) + 0.05);
}

/**
 * The ink of the number/symbol drawn on a card of colour `fillHex`: white while
 * it holds `GLYPH_MIN_CONTRAST`, else the dark card ink (`--blackCard`).
 */
export function glyphInkFor(fillHex: string): string {
	return whiteContrastOn(fillHex) >= GLYPH_MIN_CONTRAST
		? NEUTRAL_CARD_COLORS.white
		: NEUTRAL_CARD_COLORS.black;
}

/**
 * The fill colour of a card token. The suits take the friendly palette in the
 * light scheme and, with the option on, in dark mode as well; the neutral body
 * follows the scheme only. An unknown token gets the generic card body.
 */
export function cardColorFor(
	token: string | undefined,
	scheme: ColorScheme,
	colourBlindFriendly = false
): string {
	const palette = sceneTheme(scheme);
	if (
		usesFriendlySuits(scheme, colourBlindFriendly) &&
		token !== undefined &&
		Object.hasOwn(LIGHT_CARD_COLORS, token)
	) {
		return LIGHT_CARD_COLORS[token as CardColorName];
	}
	// INFO: the generic face is a scheme neutral, never pure white.
	if (token === "white") return palette.cardWhite;
	const known = token !== undefined && Object.hasOwn(CARD_COLOR_MAP, token);
	return known ? CARD_COLOR_MAP[token] : palette.cardWhite;
}

/**
 * Seat identity colours, cycled by seat index rather than picked per player.
 * Same four colours as the cards, ordered so the first two seats — the local
 * player and the opponent most often opposite them — land on the two that
 * read most distinctly from each other.
 */
export const SEAT_COLOR_ORDER: CardColorName[] = ["blue", "green", "red", "yellow"];

export const PLAYER_COLORS: string[] = SEAT_COLOR_ORDER.map((name) => CARD_PALETTE[name].base);

/**
 * Seat fills for the light table (`--table` light, `#d2cec3`). Red and blue
 * already clear the 3:1 non-text floor there; green and yellow are taken
 * darker versions of the same hue. The four still read as one family.
 */
export const SEAT_COLORS_LIGHT_TABLE: Record<CardColorName, string> = {
	red: "#bd3130",
	green: "#2f7a2b",
	blue: "#0470dd",
	yellow: "#8a6f14"
};

/** Cycles a seat index onto its colour for the running scheme. */
export function seatColorFor(seatIndex: number, scheme: ColorScheme): string {
	const fills =
		scheme === "light"
			? SEAT_COLOR_ORDER.map((name) => SEAT_COLORS_LIGHT_TABLE[name])
			: PLAYER_COLORS;
	const index = seatIndex < 0 ? 0 : seatIndex % fills.length;
	return fills[index];
}
