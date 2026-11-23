/**
 * @file cardFaceThumb.ts
 * @brief The composed card face a collection tile draws for a `card_face`
 * item: the representative gallery face, its card colour and the whole pixel
 * scale that fills the tile.
 */

import type { CatalogueItem, ItemAsset } from "$lib/avatar/types";
import { BASE_CARD_FOLDER, type CardValueFace } from "$lib/cards/skinFaces";
import {
	CARD_FACE_PX,
	cardFaceScale,
	FIRST_GALLERY_FACE,
	galleryColour,
	galleryFaces,
	initialGalleryFace,
	type GalleryColour
} from "$lib/shop/skinGallery";

export type CardFaceThumb = {
	asset: ItemAsset;
	face: CardValueFace;
	colour: GalleryColour;
};

/** The composed face of an empty slot: the standard deck's first face. */
export const DEFAULT_CARD_FACE: Omit<CardFaceThumb, "asset"> = {
	face: FIRST_GALLERY_FACE,
	colour: galleryColour(FIRST_GALLERY_FACE)
};

/** True when a skin asset has enough face art to compose a real card. */
function hasFaceArt(asset: ItemAsset): boolean {
	if (asset.kind !== "still" || asset.path === "") return false;
	if (asset.path !== BASE_CARD_FOLDER) return true;
	return asset.faces === undefined || Object.keys(asset.faces).length > 0;
}

/**
 * The face and border a card_face tile composes, or null when the item is not
 * a card face or its asset has no face art, so the tile falls back to the
 * plain poster.
 */
export function cardFaceThumb(item: CatalogueItem): CardFaceThumb | null {
	if (item.slot !== "card_face" || !item.asset || !hasFaceArt(item.asset)) return null;
	const faces = galleryFaces(item.asset);
	const face = initialGalleryFace(faces);
	return { asset: item.asset, face, colour: galleryColour(face) };
}

/** The whole pixel scale that fits a card face in a square tile. */
export function cardFaceTileScale(tilePx: number): number {
	return cardFaceScale(tilePx, tilePx);
}

/** The art size of the composed card at this scale, in CSS pixels. */
export function cardFaceTileBox(scale: number): { width: number; height: number } {
	return { width: CARD_FACE_PX.width * scale, height: CARD_FACE_PX.height * scale };
}
