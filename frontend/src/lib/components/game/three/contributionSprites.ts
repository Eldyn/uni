/**
 * @file contributionSprites.ts
 * @brief Pure mapping from composed contribution layers to renderable sprite
 *        planes.
 *
 * The server publishes a bundle-qualified sprite as a same-origin asset URL
 * (`defs`); the renderer draws one full-card plane per winning slot, stacked in
 * slot order between the art and the value layer. No DOM or three.js import, so
 * the geometry and ordering are testable as plain data.
 */

import type { ComposedFace } from "./faceCompositor";

/** @brief One sprite plane the renderer stacks on a card front. */
export interface SpritePlane {
	/** Slot that won the contribution, e.g. `base`, `value` or `overlay`. */
	slot: string;
	/** Same-origin asset URL published for the slot. */
	sprite: string;
	/** Optional tint applied to the sprite's alpha pixels. */
	tint?: string;
	/** Z offset; strictly increasing in slot order. */
	z: number;
}

/**
 * @brief One plane per composed layer that names a sprite.
 *
 * `baseZ`/`topZ` bracket the layer band (art to value today); planes are spread
 * evenly so later slots draw above earlier ones without reaching `topZ`.
 */
export function contributionSpritePlanes(
	composed: ComposedFace | undefined,
	baseZ: number,
	topZ: number
): SpritePlane[] {
	if (composed === undefined) return [];
	const layers = composed.layers.filter(
		(layer) => layer.sprite !== undefined && layer.sprite !== ""
	);
	const count = layers.length;
	return layers.map((layer, index) => {
		const plane: SpritePlane = {
			slot: layer.slot,
			sprite: layer.sprite as string,
			z: baseZ + ((topZ - baseZ) * (index + 1)) / (count + 1)
		};
		if (layer.tint !== undefined) plane.tint = layer.tint;
		return plane;
	});
}
