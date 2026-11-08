/**
 * @file backdropUrl.ts
 * @brief Resolves the art URL of the equipped `background` cosmetic, the
 * backdrop behind the 3D table. Null means the default flat table colour.
 */

import { getItem } from "$lib/avatar/catalogue";
import { assetUrl } from "$lib/utils/assetUrl";

/** The backdrop art URL, or null for no, an unknown or a wrong-slot item. */
export function backdropUrl(itemId: string | null): string | null {
	if (!itemId) return null;

	const item = getItem(itemId);
	return item?.slot === "background" ? assetUrl(`/assets/${item.asset.path}`) : null;
}
