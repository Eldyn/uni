import type { PixelImage } from "./pixels";
import { frameOffset } from "./sockets";
import { FRAME_COUNT, FRAME_SIZE, type Catalogue, type CatalogueItem } from "./types";

/** A pixel box inside one frame: `right` and `bottom` are exclusive. */
export interface ArtBounds {
	left: number;
	top: number;
	right: number;
	bottom: number;
}

/**
 * The box that holds every opaque pixel the item draws inside the frame,
 * over all bob frames, placed the same way the bake places it: a strip frame
 * at the frame origin, a still at its socket plus bob, clipped to the frame.
 * Null when the item draws nothing inside the frame.
 */
export function itemArtBounds(
	image: PixelImage,
	item: CatalogueItem,
	shapeId: string,
	shapeSockets: Catalogue["shape_sockets"]
): ArtBounds | null {
	const strip = item.asset.kind === "strip";
	let left = FRAME_SIZE;
	let top = FRAME_SIZE;
	let right = 0;
	let bottom = 0;

	for (let frame = 0; frame < FRAME_COUNT; frame++) {
		const [offsetX, offsetY] = frameOffset(shapeId, item, frame, shapeSockets);
		const sourceX = strip ? frame * FRAME_SIZE : 0;

		for (let row = 0; row < FRAME_SIZE && row < image.height; row++) {
			const y = row + offsetY;
			if (y < 0 || y >= FRAME_SIZE) continue;

			for (let column = 0; column < FRAME_SIZE; column++) {
				const x = column + offsetX;
				if (x < 0 || x >= FRAME_SIZE || sourceX + column >= image.width) continue;
				if (image.data[(row * image.width + sourceX + column) * 4 + 3] === 0) continue;

				left = Math.min(left, x);
				top = Math.min(top, y);
				right = Math.max(right, x + 1);
				bottom = Math.max(bottom, y + 1);
			}
		}
	}

	return right > left && bottom > top ? { left, top, right, bottom } : null;
}
