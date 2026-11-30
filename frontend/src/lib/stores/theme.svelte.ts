/**
 * The live colour scheme, matched once against the media query the DOM
 * uses and kept live so toggling the OS theme re-tints the canvas without a
 * reload. Every canvas-side consumer reads `scheme` or `palette` from here;
 * nothing else calls `matchMedia` for the colour scheme.
 */

import {
	LIGHT_SCHEME_QUERY,
	sceneTheme,
	schemeFromMatches,
	type ColorScheme,
	type SceneTheme
} from "$lib/theme";
import { cardColorFor, cardPaletteKey, type CardPaletteKey } from "$lib/palette";
import { storeRenderSettings } from "$stores/renderSettings.svelte";

function mediaMatches(query: string): boolean {
	return typeof window !== "undefined" && window.matchMedia(query).matches;
}

class StoreTheme {
	scheme = $state<ColorScheme>(schemeFromMatches(mediaMatches(LIGHT_SCHEME_QUERY)));

	constructor() {
		if (typeof window === "undefined") return;
		window.matchMedia(LIGHT_SCHEME_QUERY).addEventListener("change", (event) => {
			this.scheme = schemeFromMatches(event.matches);
		});
	}

	get palette(): SceneTheme {
		return sceneTheme(this.scheme);
	}
}

export const storeTheme = new StoreTheme();

/**
 * The fill of one card token on the running scheme and palette option. Every
 * card surface — hand, table, piles, previews, the face atlas — reads this, so
 * one place decides what "red" means.
 */
export function cardColor(token: string | undefined): string {
	return cardColorFor(token, storeTheme.scheme, storeRenderSettings.colourBlindCards);
}

/** The face-atlas slot key for the running scheme and palette option. */
export function currentCardPaletteKey(): CardPaletteKey {
	return cardPaletteKey(storeTheme.scheme, storeRenderSettings.colourBlindCards);
}
