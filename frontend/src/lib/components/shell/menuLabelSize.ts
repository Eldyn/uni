/**
 * The first-paint estimate of the label size; fitMenuLabel then fits the
 * label to the real tile. A tile is 5rem wide with 4 px padding on each side
 * (16 px root).
 */
export const MENU_TILE_TEXT_WIDTH_PX = 72;
export const MENU_LABEL_MAX_PX = 10.4;
export const MENU_LABEL_MIN_PX = 6;

/** INFO: advance of a Latin or Cyrillic glyph of the tiny font, in em. Measured
 *  up to 0.83 em ("Leaderboard" in Habbo), so this errs on the wide side. */
const NARROW_GLYPH_EM = 0.85;
const WIDE_GLYPH_EM = 1;
/** First code point of the CJK blocks (full-width glyphs). */
const FIRST_WIDE_CODE_POINT = 0x2e80;

function glyphEm(character: string): number {
	const codePoint = character.codePointAt(0) ?? 0;
	return codePoint >= FIRST_WIDE_CODE_POINT ? WIDE_GLYPH_EM : NARROW_GLYPH_EM;
}

/** Width in em of the widest word; the label wraps on spaces only. */
export function widestWordEm(label: string): number {
	const words = label.split(/\s+/).filter((word) => word.length > 0);
	const widths = words.map((word) =>
		[...word].reduce((total, character) => total + glyphEm(character), 0)
	);
	return Math.max(0, ...widths);
}

/** Largest font size (px, one decimal) at which the widest word fits the tile. */
export function menuLabelFontSizePx(label: string): number {
	const widest = widestWordEm(label);
	if (widest === 0) return MENU_LABEL_MAX_PX;
	const fitted = Math.floor((MENU_TILE_TEXT_WIDTH_PX / widest) * 10) / 10;
	return Math.min(MENU_LABEL_MAX_PX, Math.max(MENU_LABEL_MIN_PX, fitted));
}

/** Passes of fitMenuLabel; a pixel font does not scale exactly linearly. */
const FIT_PASSES = 12;
/** The step down when the words fit but too many lines make the tile tall. */
const LINE_FIT_STEP_PX = 0.5;

/**
 * Sets the largest label font size (px, one decimal) at which the widest word
 * of `label` fits the content box of `tile` and the wrapped lines keep the
 * tile square. It measures the live layout, so the real font and the real
 * root size count. Does nothing without a layout.
 */
export function fitMenuLabel(label: HTMLElement, tile: HTMLElement): void {
	const tileStyle = getComputedStyle(tile);
	const padding =
		(Number.parseFloat(tileStyle.paddingLeft) || 0) +
		(Number.parseFloat(tileStyle.paddingRight) || 0);
	const textBoxPx = tile.clientWidth - padding;
	if (!(textBoxPx > 0)) return;

	let size = MENU_LABEL_MAX_PX;
	for (let pass = 0; pass < FIT_PASSES; pass++) {
		label.style.fontSize = `${size}px`;
		const neededPx = label.scrollWidth;
		const wordsFit = neededPx <= textBoxPx;
		const staysSquare = tile.clientHeight <= tile.clientWidth;
		if ((wordsFit && staysSquare) || size === MENU_LABEL_MIN_PX) return;
		const fitted = wordsFit
			? size - LINE_FIT_STEP_PX
			: Math.floor(((size * textBoxPx) / neededPx) * 10) / 10;
		size = Math.max(MENU_LABEL_MIN_PX, Math.min(fitted, size - 0.1));
	}
	label.style.fontSize = `${size}px`;
}
