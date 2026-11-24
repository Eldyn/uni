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

import { CARD_COLOR_MAP } from "$lib/palette";
import { parseShaderParams } from "$components/game/fx/modShader";
import type { ComposedFace, ComposedFaceLayer } from "./faceCompositor";

const DEFAULT_FACE_COLOR = "#ffffff";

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
 * card.type`) or the wild colour. With no tint, the result is exactly the old
 * `CARD_COLOR_MAP[token]` lookup, so a card with no contribution renders as
 * before.
 */
export function renderedFaceFromComposed(
	composed: ComposedFace | undefined,
	fallbackColorToken: string | undefined
): RenderedFace {
	const fallbackColor = CARD_COLOR_MAP[fallbackColorToken ?? ""] ?? DEFAULT_FACE_COLOR;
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
