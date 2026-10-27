import { itemArtBounds, type ArtBounds } from "./artBounds";
import { avatarAssetUrl } from "./bakeCache";
import { decodePng } from "./browser";
import { getCatalogue } from "./catalogue";
import type { CatalogueItem } from "./types";

const boundsByItem = new Map<string, Promise<ArtBounds | null>>();

/**
 * The art box of an item on a shape, decoded once per item and shape. INFO: a
 * failed load resolves null (the stage then shows the whole frame) and is
 * evicted so the next view retries it.
 */
export function loadItemArtBounds(item: CatalogueItem, shapeId: string): Promise<ArtBounds | null> {
	const key = `${item.id}@${shapeId}`;
	let pending = boundsByItem.get(key);
	if (!pending) {
		pending = decodePng(avatarAssetUrl(item.asset.path))
			.then((image) => itemArtBounds(image, item, shapeId, getCatalogue().shape_sockets))
			.catch(() => {
				boundsByItem.delete(key);
				return null;
			});
		boundsByItem.set(key, pending);
	}
	return pending;
}
