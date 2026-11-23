/**
 * @file backdropParams.ts
 * @brief Pure inputs of the Shop and My Collection backdrop: the size of the
 * dither grid the canvas is drawn at, and the palette uniforms.
 */

import {
	HOME_BACKGROUND_BASE_HEX,
	HOME_BACKGROUND_HINT_HEX,
	hexToRgb01
} from "$lib/shaders/homePalette";

/** Square cells across the canvas width. Equal to the home ripple grid. */
export const BACKDROP_GRID_COLUMNS = 180;
/**
 * Largest dim a screen may ask for. The dim fades the card faces only; the
 * field stays the base color at every dim (see backdrop.glsl.ts).
 */
export const BACKDROP_MAX_SHADE = 0.5;

export interface BackdropGridSize {
	columns: number;
	rows: number;
}

export interface BackdropUniforms {
	base: [number, number, number];
	hint: [number, number, number];
	shade: number;
}

/**
 * The canvas draws one pixel per dither cell and CSS scales it up, so the
 * fragment cost is one grid (about 20k cells on a desktop) at any DPR.
 */
export function backdropGridSize(cssWidth: number, cssHeight: number): BackdropGridSize {
	const columns = BACKDROP_GRID_COLUMNS;
	if (!(cssWidth > 0) || !(cssHeight > 0)) return { columns, rows: 1 };
	return { columns, rows: Math.max(1, Math.round((columns * cssHeight) / cssWidth)) };
}

export function backdropUniforms(dim: number): BackdropUniforms {
	const shade = Number.isFinite(dim) ? Math.min(Math.max(dim, 0), BACKDROP_MAX_SHADE) : 0;
	return {
		base: hexToRgb01(HOME_BACKGROUND_BASE_HEX),
		hint: hexToRgb01(HOME_BACKGROUND_HINT_HEX),
		shade
	};
}
