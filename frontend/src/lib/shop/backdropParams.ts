/**
 * @file backdropParams.ts
 * @brief Pure inputs of the Shop and My Collection backdrop: the backing-store
 * size the full-pane shader draws at, and the palette uniforms.
 */

import { hexToRgb01 } from "$lib/shaders/homePalette";
import { sceneTheme, type ColorScheme } from "$lib/theme";

/**
 * Backing-store scale against CSS pixels. The backdrop deliberately renders
 * below CSS resolution so the pixel art reads chunkier; the canvas is
 * CSS-upscaled with image-rendering: pixelated.
 */
export const BACKDROP_RENDER_SCALE = 0.6;

/** The DPR never raises the scale above CSS pixels. */
export const BACKDROP_MAX_PIXEL_RATIO = 1;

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
	mid: [number, number, number];
	hint: [number, number, number];
	shade: number;
}

/**
 * Backing-store size in device pixels: BACKDROP_RENDER_SCALE of the CSS
 * size, with the DPR capped at 1 so a retina screen does not add pixels.
 */
export function backdropRenderSize(
	cssWidth: number,
	cssHeight: number,
	pixelRatio = 1
): BackdropSize {
	if (!(cssWidth > 0) || !(cssHeight > 0)) return { width: 1, height: 1 };
	const dpr = Number.isFinite(pixelRatio) && pixelRatio > 0 ? pixelRatio : 1;
	const ratio = BACKDROP_RENDER_SCALE * Math.min(dpr, BACKDROP_MAX_PIXEL_RATIO);
	return {
		width: Math.max(1, Math.round(cssWidth * ratio)),
		height: Math.max(1, Math.round(cssHeight * ratio))
	};
}

export function backdropUniforms(dim: number, scheme: ColorScheme = "dark"): BackdropUniforms {
	const shade = Number.isFinite(dim) ? Math.min(Math.max(dim, 0), BACKDROP_MAX_SHADE) : 0;
	const palette = sceneTheme(scheme);
	return {
		base: hexToRgb01(palette.homeBase),
		mid: hexToRgb01(palette.homeMid),
		hint: hexToRgb01(palette.homeHint),
		shade
	};
}
