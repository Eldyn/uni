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
 * PENDING: the light-mode suit hexes. The owner supplied `#1790df` for all four
 * suits, which cannot be right for four distinct suits, so the suits keep their
 * dark hexes in both schemes until the four light values arrive. Fill this in
 * with the real light hexes; nothing else has to change.
 */
export const LIGHT_CARD_COLORS: Partial<Record<CardColorName, string>> = {};

/** Card `type` → fill colour, covering the neutral faces too. */
export const CARD_COLOR_MAP: Record<string, string> = {
	red: CARD_PALETTE.red.base,
	green: CARD_PALETTE.green.base,
	blue: CARD_PALETTE.blue.base,
	yellow: CARD_PALETTE.yellow.base,
	white: NEUTRAL_CARD_COLORS.white,
	black: NEUTRAL_CARD_COLORS.black
};

/**
 * The fill colour of a card token in one scheme. The suits read the same in
 * both schemes until the pending light hexes land; only the neutral body
 * follows the theme. An unknown token gets the generic card body.
 */
export function cardColorFor(token: string | undefined, scheme: ColorScheme): string {
	const palette = sceneTheme(scheme);
	if (scheme === "light" && token !== undefined) {
		if (Object.hasOwn(LIGHT_CARD_COLORS, token)) {
			const light = LIGHT_CARD_COLORS[token as CardColorName];
			if (light !== undefined) return light;
		}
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

export const PLAYER_COLORS_LIGHT: string[] = SEAT_COLOR_ORDER.map(
	(name) => CARD_PALETTE[name].light
);

/** Cycles a seat index onto its colour, wrapping past the fourth seat. */
export function playerColorFor(seatIndex: number): string {
	if (seatIndex < 0) return PLAYER_COLORS[0];
	return PLAYER_COLORS[seatIndex % PLAYER_COLORS.length];
}
