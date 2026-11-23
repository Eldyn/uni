/**
 * @file tileMode.svelte.ts
 * @brief The session's My Collection tile icon mode: Item (the item alone on
 * the grey dummy) or Avatar (the item worn by the viewer's current look).
 *
 * The choice is a plain rune, so it survives slot changes and section
 * switches and resets with the page. It is never saved to the backend.
 */

import type { TileIconMode } from "$lib/shop/itemView";

class StoreTileMode {
	mode = $state<TileIconMode>("item");

	reset(): void {
		this.mode = "item";
	}
}

export const storeTileMode = new StoreTileMode();
