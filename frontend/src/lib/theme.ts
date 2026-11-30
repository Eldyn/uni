/**
 * The one place that turns the page's colour scheme into the values the
 * canvas cannot read from CSS: the home/shop backdrop palette, the card body
 * neutral, the scene neutral (avatar tint, seat backing), the dust motes and
 * the glint strength.
 *
 * The signal is the same media query `app.css` switches its light block on, so
 * the DOM and the scene can never disagree about which scheme is running.
 * `$stores/theme.svelte` owns the live match; this module stays pure, so a test
 * reads both entries without a DOM.
 */

import {
	HOME_BACKGROUND_BASE_HEX,
	HOME_BACKGROUND_HINT_HEX,
	HOME_BACKGROUND_MID_HEX
} from "$lib/shaders/homePalette";

export type ColorScheme = "light" | "dark";

/** The DOM's light switch: `@media (prefers-color-scheme: light)` in app.css. */
export const LIGHT_SCHEME_QUERY = "(prefers-color-scheme: light)";

/** Maps a `MediaQueryList.matches` flag onto the scheme name. */
export function schemeFromMatches(matchesLight: boolean): ColorScheme {
	return matchesLight ? "light" : "dark";
}

/** The values a canvas or a texture bake needs for one colour scheme. */
export interface SceneTheme {
	/** Flat backdrop field, `--bg` in the same scheme. */
	homeBase: number;
	/** Broad glow tone between base and hint. */
	homeMid: number;
	/** The recorded backdrop accent tone. */
	homeHint: number;
	/**
	 * The tone the ripple and field lines draw at full ink. Dark: the hint. Light:
	 * the hint faded so muted copy over a ripple stays readable.
	 */
	homeInk: number;
	/** Body colour of a generic/white card face. Never pure white. */
	cardWhite: string;
	/** A white 3D surface: the avatar tint and the bot seat rim. */
	neutral: string;
	/**
	 * Ink for a seat's label glyph and its inactive rail, and for the bot seat
	 * rim: the pole opposite the table, so a name reads on either felt.
	 */
	seatInk: string;
	/** The halo behind a seat label glyph, the felt's own tone. */
	seatHalo: string;
	/** Ambient dust motes over the playmat, as 0xRRGGBB. */
	dustColor: number;
	/** The pulse a targeted seat or pile takes: the opposite pole of the table. */
	targetHighlight: string;
	/** Additive glint painted across a card face. */
	glintStrength: number;
}

/**
 * Dark is the shipped look. Every value here is the constant the scene used
 * before the theme resolver existed, except `cardWhite`: the owner moved the
 * dark generic card body from `#ffffff` to `#aaaaaa` ("never pure white").
 */
export const DARK_SCENE_THEME: SceneTheme = {
	homeBase: HOME_BACKGROUND_BASE_HEX,
	homeMid: HOME_BACKGROUND_MID_HEX,
	homeHint: HOME_BACKGROUND_HINT_HEX,
	homeInk: HOME_BACKGROUND_HINT_HEX,
	// INFO: a white card body at #ffffff glares against the page; the owner
	// set the dark neutral to #aaaaaa.
	cardWhite: "#aaaaaa",
	neutral: "#ffffff",
	seatInk: "#ffffff",
	seatHalo: "rgba(0, 0, 0, 0.9)",
	targetHighlight: "#ffffff",
	dustColor: 0x9aa0a6,
	glintStrength: 0.85
};

/**
 * Light: warm paper, matching `--bg` of the light block. The backdrop hint is
 * the owner's recorded candidate for the backdrop blue (`#1790df`); it is a
 * scene colour only and is not a suit hex.
 */
export const LIGHT_SCENE_THEME: SceneTheme = {
	homeBase: 0xf4f2ec,
	homeMid: 0xe9e6dc,
	homeHint: 0x1790df,
	// INFO: about 15% of the hint over the base. Every light copy token keeps
	// 4.5:1 on it; at the full hint muted copy fell to about 2:1.
	homeInk: 0xd6e5ec,
	cardWhite: "#e0e0e0",
	neutral: "#e0e0e0",
	// INFO: white text and a white rim vanish on the light felt, so the ink
	// flips; the halo becomes the page's own paper tone.
	seatInk: "#17131f",
	seatHalo: "rgba(244, 242, 236, 0.9)",
	// INFO: white would vanish on the light table; the pulse goes dark.
	targetHighlight: "#17131f",
	// INFO: darker than the dark-mode grey, so a mote reads as dust on the light
	// table instead of a glow on a dark one.
	dustColor: 0x4a4f55,
	// INFO: an additive highlight halves in size on a light scene.
	glintStrength: 0.45
};

/** The scene palette for one scheme. */
export function sceneTheme(scheme: ColorScheme): SceneTheme {
	return scheme === "light" ? LIGHT_SCENE_THEME : DARK_SCENE_THEME;
}
