/**
 * @file renderedFace.ts
 * @brief Maps a composed card face onto the colour the current renderer can
 * express.
 *
 * The compositor resolves sprite, shader, surface and tint contributions. The
 * shipped renderer has no live sprite/shader path yet, so only the topmost
 * winning tint can be applied: it replaces the baked face colour. A card whose
 * composition has no tint keeps the baked fallback exactly as before.
 *
 * No Svelte, DOM or three.js import: the renderer tests this as plain data.
 */

import { cardColorFor } from "$lib/palette";
import type { ColorScheme } from "$lib/theme";
import { parseShaderParams } from "$components/game/fx/modShader";
import type { ComposedFace, ComposedFaceLayer } from "./faceCompositor";

/** @brief The subset of a composed face the current renderer applies. */
export interface RenderedFace {
	/** Effective card colour, as a CSS colour string. */
	color: string;
	/** Winning contribution tint, when one supplies the colour. */
	tint?: string;
	/** Topmost winning resolved shader, when one supplies the face. */
	shader?: { url: string; hash?: string; params: number[][] };
	/** Compositor cache key, when a defs kind composed this face. */
	cacheKey?: string;
	/** True when the baked fallback supplies the colour. */
	fallback: boolean;
}

/** The topmost winning layer that states a tint. */
function topTint(layers: readonly ComposedFaceLayer[]): string | undefined {
	for (let index = layers.length - 1; index >= 0; index -= 1) {
		const tint = layers[index].tint;
		if (tint !== undefined) return tint;
	}
	return undefined;
}

/** The topmost winning layer with a server-resolved shader. */
function topShader(layers: readonly ComposedFaceLayer[]): RenderedFace["shader"] {
	for (let index = layers.length - 1; index >= 0; index -= 1) {
		const layer = layers[index];
		if (layer.shaderUrl === undefined) continue;
		return {
			url: layer.shaderUrl,
			...(layer.shaderHash === undefined ? {} : { hash: layer.shaderHash }),
			params: parseShaderParams(layer.parameters)
		};
	}
	return undefined;
}

/**
 * @brief Resolves the effective face colour for one composed card.
 *
 * `fallbackColorToken` is the existing face colour token (`facePlan.color ??
 * card.type`) or the wild colour. `scheme` and `colourBlindFriendly` pick the
 * card palette: the friendly suit fills apply in the light scheme and, with the
 * option on, in dark mode too; the generic body is the scheme's neutral grey
 * instead of pure white.
 */
export function renderedFaceFromComposed(
	composed: ComposedFace | undefined,
	fallbackColorToken: string | undefined,
	scheme: ColorScheme = "dark",
	colourBlindFriendly = false
): RenderedFace {
	const fallbackColor = cardColorFor(fallbackColorToken, scheme, colourBlindFriendly);
	const tint = composed === undefined ? undefined : topTint(composed.layers);
	const shader = composed === undefined ? undefined : topShader(composed.layers);
	const result: RenderedFace = {
		color: tint ?? fallbackColor,
		fallback: tint === undefined
	};
	if (tint !== undefined) result.tint = tint;
	if (shader !== undefined) result.shader = shader;
	if (composed !== undefined) result.cacheKey = composed.cacheKey;
	return result;
}
