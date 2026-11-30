/**
 * @file skinPaths.ts
 * @brief Resolves card face and card back URLs for the equipped cosmetics.
 *
 * A `card_face` catalogue asset is a folder of per-face PNGs, and it may map
 * single faces to their own art in `asset.faces`. A `card_back` asset is the
 * PNG itself. With no equipped (or an unknown) item, the base card art is used.
 */

import { getItem } from "$lib/avatar/catalogue";
import type { CatalogueItem, ItemAsset } from "$lib/avatar/types";
import { contentAssetUrl } from "$lib/content/contentAssetUrl";
import { assetUrl } from "$lib/utils/assetUrl";
import { isSkinFaceName } from "./skinFaces";

const BASE_CARDS = "/assets/cards";
const ASSETS = "/assets";

/** The catalogue item when `itemId` is equipped in `slot`. */
function skinItem(
	itemId: string | null | undefined,
	slot: "card_face" | "card_back"
): CatalogueItem | null {
	if (!itemId) return null;

	const item = getItem(itemId);
	return item?.slot === slot ? item : null;
}

/** The URL of a table cosmetic art path: built-in under `/assets/` or live content. */
export function tableArtUrl(path: string): string {
	return contentAssetUrl(path) ?? assetUrl(`${ASSETS}/${path}`);
}

/**
 * @brief Every URL that may draw face `value` in the skin `asset`, best first:
 * the skin's own art for that face, its folder file, then the base art.
 * @param value The face name, e.g. `"7"`, `"+2"` or `"border"`.
 * @param asset The `card_face` item asset; null draws the base art.
 */
export function skinFaceUrlCandidates(value: string, asset: ItemAsset | null): string[] {
	const base = assetUrl(`${BASE_CARDS}/${value}.png`);
	if (!asset) return [base];

	const facePath = asset.kind === "still" && isSkinFaceName(value) ? asset.faces?.[value] : null;
	const candidates = [
		facePath ? tableArtUrl(facePath) : null,
		assetUrl(`${ASSETS}/${asset.path}/${value}.png`),
		base
	];
	return [...new Set(candidates.filter((url): url is string => url !== null))];
}

/**
 * @brief Every URL that may draw face `value` under the equipped skin, best first.
 * @param faceItemId The equipped `card_face` catalogue item, if any.
 */
export function cardFaceUrlCandidates(
	value: string,
	faceItemId: string | null | undefined
): string[] {
	return skinFaceUrlCandidates(value, skinItem(faceItemId, "card_face")?.asset ?? null);
}

/**
 * @brief The URLs that may draw the untinted glyph layer of face `value`.
 *
 * The base deck ships `glyph/<value>.png`. A skin draws a glyph only when its
 * own folder ships one, so there is no base fallback: a skin without a glyph
 * keeps its own look.
 * @param value The face name, e.g. `"7"` or `"+2"`.
 * @param faceItemId The equipped `card_face` catalogue item, if any.
 */
export function glyphUrlCandidates(value: string, faceItemId: string | null | undefined): string[] {
	const item = skinItem(faceItemId, "card_face");
	// INFO: an equipped skin never borrows the base deck's glyph, so a skin
	//  without its own file draws none.
	if (!item) return faceItemId ? [] : [assetUrl(`${BASE_CARDS}/glyph/${value}.png`)];
	return [assetUrl(`${ASSETS}/${item.asset.path}/glyph/${value}.png`)];
}

/**
 * @brief URL of the card face for `value`, skinned by `faceItemId`.
 * @param value The card value, e.g. `"7"` or `"+2"`.
 * @param faceItemId The equipped `card_face` catalogue item, if any.
 */
export function cardFaceUrl(value: string, faceItemId: string | null | undefined): string {
	return cardFaceUrlCandidates(value, faceItemId)[0];
}

/**
 * @brief URL of the card back, skinned by `backItemId`.
 * @param backItemId The equipped `card_back` catalogue item, if any.
 */
export function cardBackUrl(backItemId: string | null | undefined): string {
	const path = skinItem(backItemId, "card_back")?.asset.path;
	return path ? tableArtUrl(path) : assetUrl(`${BASE_CARDS}/back.png`);
}
