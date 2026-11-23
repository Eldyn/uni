/**
 * @file backdropParams.ts
 * @brief Pure inputs of the Shop and My Collection backdrop: the backing-store
 * size the full-pane shader draws at, and the palette uniforms.
 */

import {
	HOME_BACKGROUND_BASE_HEX,
	HOME_BACKGROUND_HINT_HEX,
	hexToRgb01
} from "$lib/shaders/homePalette";

/**
 * Largest device-pixel ratio the backdrop renders at. A 1x display draws one
 * canvas pixel per CSS pixel; a high-DPR display gains a little crispness,
 * but the full-pane fragment cost stays bounded.
 */
export const BACKDROP_MAX_PIXEL_RATIO = 1.5;

/**
 * Largest dim a screen may ask for. The dim fades the cards only; the void
 * stays the base colour at every dim (see backdrop.glsl.ts).
 */
export const BACKDROP_MAX_SHADE = 0.5;

export interface BackdropSize {
	width: number;
	height: number;
}

export interface BackdropUniforms {
	base: [number, number, number];
	hint: [number, number, number];
	shade: number;
}

/**
 * Backing-store size in device pixels: CSS pixels at 1x, never below CSS
 * pixels, and never above BACKDROP_MAX_PIXEL_RATIO so a 3x or 4x screen does
 * not multiply the full-pane fragment cost.
 */
export function backdropRenderSize(
	cssWidth: number,
	cssHeight: number,
	pixelRatio = 1
): BackdropSize {
	if (!(cssWidth > 0) || !(cssHeight > 0)) return { width: 1, height: 1 };
	const ratio = Math.min(
		Math.max(Number.isFinite(pixelRatio) ? pixelRatio : 1, 1),
		BACKDROP_MAX_PIXEL_RATIO
	);
	return {
		width: Math.max(1, Math.round(cssWidth * ratio)),
		height: Math.max(1, Math.round(cssHeight * ratio))
	};
}

export function backdropUniforms(dim: number): BackdropUniforms {
	const shade = Number.isFinite(dim) ? Math.min(Math.max(dim, 0), BACKDROP_MAX_SHADE) : 0;
	return {
		base: hexToRgb01(HOME_BACKGROUND_BASE_HEX),
		hint: hexToRgb01(HOME_BACKGROUND_HINT_HEX),
		shade
	};
}
