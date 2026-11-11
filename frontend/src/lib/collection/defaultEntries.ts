/**
 * @file defaultEntries.ts
 * @brief The built-in Default entry of each table cosmetic slot. It is always
 * owned, never sold, and equipping it clears the slot, so the game shows the
 * standard look again.
 */

import { cardBackUrl, cardFaceUrl } from "$lib/cards/skinPaths";
import { playmatUrls } from "$lib/components/game/three/playmatSrc";
import { isCosmeticSlot, type CosmeticSlot } from "$lib/avatar/types";
import { sectionSlots } from "$lib/collection/collectionRows";
import type { CollectionSection } from "$stores/shopSpace.svelte";

const DEFAULT_ENTRY_PREFIX = "default:";
/** The card value the Default card face tile shows, as item posters do. */
const POSTER_CARD_VALUE = "7";

export interface DefaultEntry {
	slot: CosmeticSlot;
	/** A tile id no catalogue item can use. */
	id: string;
}

export function defaultEntryId(slot: CosmeticSlot): string {
	return `${DEFAULT_ENTRY_PREFIX}${slot}`;
}

export function isDefaultEntryId(id: string): boolean {
	return id.startsWith(DEFAULT_ENTRY_PREFIX);
}

/** The Default entries of a collection section, in the section's slot order. */
export function defaultEntries(section: CollectionSection): DefaultEntry[] {
	return sectionSlots(section)
		.filter(isCosmeticSlot)
		.map((slot) => ({ slot, id: defaultEntryId(slot) }));
}

/** The standard art of an empty slot; null for the flat table colour. */
export function defaultArtUrl(slot: CosmeticSlot): string | null {
	switch (slot) {
		case "card_face":
			return cardFaceUrl(POSTER_CARD_VALUE, null);
		case "card_back":
			return cardBackUrl(null);
		case "playmat":
			return playmatUrls(null).desktop;
		case "background":
			return null;
	}
}
