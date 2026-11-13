import { skinFaceUrlCandidates, tableArtUrl } from "$lib/cards/skinPaths";
import type { CatalogueItem } from "./types";

/** The face a card face skin shows as its still art. */
const SKIN_POSTER_FACE = "7";

/** The art URL of a table cosmetic, or null for an avatar item. */
export function cosmeticArtUrl(item: CatalogueItem): string | null {
	switch (item.slot) {
		case "card_face":
			return skinFaceUrlCandidates(SKIN_POSTER_FACE, item.asset)[0];
		case "card_back":
		case "playmat":
		case "background":
			return tableArtUrl(item.asset.path);
		default:
			return null;
	}
}
