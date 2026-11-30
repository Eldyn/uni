/**
 * @file homePalette.ts
 * @brief The home screen background palette, shared with the Shop and
 * Wardrobe backdrop so both screens use the exact same colours.
 */

/** Flat field color of the dark scheme. Equals `--bg` in app.css. The light
 * scheme's entry lives in `$lib/theme`. */
export const HOME_BACKGROUND_BASE_HEX = 0x16171d;
/** Broad glow tone between base and hint, as in bg_full.png. */
export const HOME_BACKGROUND_MID_HEX = 0x1c2335;
/** The lighter ripple, field line and card color. */
export const HOME_BACKGROUND_HINT_HEX = 0x2c354d;

/** Raw 0..1 components. Not color managed on purpose (see RippleQuad). */
export function hexToRgb01(hex: number): [number, number, number] {
	return [((hex >> 16) & 255) / 255, ((hex >> 8) & 255) / 255, (hex & 255) / 255];
}

export function hexToCss(hex: number): string {
	return `#${hex.toString(16).padStart(6, "0")}`;
}

/** The flat backdrop field: the base color of every screen that hosts it. */
export const HOME_BACKGROUND_BASE_CSS = hexToCss(HOME_BACKGROUND_BASE_HEX);
/** The broad glow tone. */
export const HOME_BACKGROUND_MID_CSS = hexToCss(HOME_BACKGROUND_MID_HEX);
/** The lighter ripple, field line and card color. */
export const HOME_BACKGROUND_HINT_CSS = hexToCss(HOME_BACKGROUND_HINT_HEX);
