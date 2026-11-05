import { assetUrl } from "$lib/utils/assetUrl";
import type { CatalogueItem } from "./types";

/** The art URL of a table cosmetic, or null for an avatar item. */
export function cosmeticArtUrl(item: CatalogueItem): string | null {
	switch (item.slot) {
		case "card_face":
			return assetUrl(`/assets/${item.asset.path}/7.png`);
		case "card_back":
		case "playmat":
		case "background":
			return assetUrl(`/assets/${item.asset.path}`);
		default:
			return null;
	}
}
