/**
 * @file theme.svelte.ts
 * @brief The live colour scheme, matched once against the media query the DOM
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
