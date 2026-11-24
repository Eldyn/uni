/**
 * @file spriteSheetView.ts
 * @brief Per-entity texture view over one cached sprite-sheet image.
 *
 * `assetTextures` shares one Texture per content hash. Frame state (`repeat`
 * and `offset`) must not land on that shared object, so each entity clones the
 * texture. A clone shares the image source, so the GPU upload is not repeated.
 */

import type { Texture } from "three";
import { frameUv, type SpriteSheet } from "../entity/spriteSheet";

export function createSheetView(source: Texture): Texture {
	return source.clone();
}

export function applyFrame(view: Texture, sheet: SpriteSheet, index: number): void {
	const uv = frameUv(sheet, index);
	view.repeat.set(uv.repeatX, uv.repeatY);
	view.offset.set(uv.offsetX, uv.offsetY);
}
