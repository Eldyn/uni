/**
 * @file collectionRows.ts
 * @brief Pure item lists for the My Collection sections: featured, owned
 * and all, plus per-slot owned counts.
 */

import { isAvailable } from "$lib/avatar/catalogue";
import type { Catalogue, CatalogueItem } from "$lib/avatar/types";
import { compareRarity } from "$lib/shop/rarity";
import { shopVisibleItems } from "$lib/shop/shopRows";
import type { CollectionSection } from "$stores/shopSpace.svelte";

const AVATAR_SLOTS = [
	"shape",
	"eyes",
	"mouth",
	"head_top",
	"mask",
	"bodywear",
	"set",
	"motif"
] as const;

const MAX_FEATURED = 8;

export type SectionItems = {
	featured: CatalogueItem[];
	owned: CatalogueItem[];
	all: CatalogueItem[];
};

export type SectionItemsInput = {
	slots: readonly string[];
	catalogue: Catalogue;
	owned: ReadonlySet<string>;
	featuredIds: readonly string[];
	nowMs: number;
};

/** The catalogue slots a collection section shows. */
export function sectionSlots(section: CollectionSection): readonly string[] {
	switch (section) {
		case "avatar":
			return AVATAR_SLOTS;
		case "cards":
			return ["card_face", "card_back"];
		case "board":
			return ["playmat"];
		default:
			return [];
	}
}

/** Whether the item is a secret the player has not unlocked yet. */
export function isLockedSecret(item: CatalogueItem, owned: ReadonlySet<string>): boolean {
	return item.secret != null && !owned.has(item.id);
}

/**
 * The id a tile may show in the page: a locked secret gets an opaque, stable
 * one, so its real id never reaches the DOM before it is owned.
 */
export function publicItemId(
	item: CatalogueItem,
	owned: ReadonlySet<string>,
	catalogue: Catalogue
): string {
	if (!isLockedSecret(item, owned)) return item.id;
	return `secret:${catalogue.items.findIndex((entry) => entry.id === item.id)}`;
}

function isOwnedOrStarter(item: CatalogueItem, owned: ReadonlySet<string>): boolean {
	return owned.has(item.id) || item.starter === true;
}

function collectionCandidates(
	catalogue: Catalogue,
	slots: readonly string[],
	owned: ReadonlySet<string>,
	nowMs: number
): CatalogueItem[] {
	const now = new Date(nowMs);
	return catalogue.items.filter((item) => {
		if (!slots.includes(item.slot) || item.unlisted === true) return false;
		if (owned.has(item.id)) return true;
		return item.hidden !== true && isAvailable(item, now);
	});
}

/** The featured, owned and full lists of one collection section. */
export function buildSectionItems(input: SectionItemsInput): SectionItems {
	const { slots, catalogue, owned, featuredIds, nowMs } = input;
	const candidates = collectionCandidates(catalogue, slots, owned, nowMs);

	const shopVisible = shopVisibleItems(candidates, owned, nowMs);
	const featured = featuredIds
		.map((id) => shopVisible.find((item) => item.id === id))
		.filter((item): item is CatalogueItem => item !== undefined && !owned.has(item.id))
		.slice(0, MAX_FEATURED);

	const all = candidates
		.map((item, index) => ({ item, index }))
		.sort(
			(a, b) =>
				Number(isLockedSecret(a.item, owned)) - Number(isLockedSecret(b.item, owned)) ||
				compareRarity(a.item.rarity, b.item.rarity) ||
				a.index - b.index
		)
		.map(({ item }) => item);

	return {
		featured,
		owned: candidates.filter((item) => isOwnedOrStarter(item, owned)),
		all
	};
}

/** How many of a slot's candidate items the player owns. */
export function slotCount(
	slot: string,
	catalogue: Catalogue,
	owned: ReadonlySet<string>,
	nowMs: number
): { owned: number; total: number } {
	const candidates = collectionCandidates(catalogue, [slot], owned, nowMs);
	return {
		owned: candidates.filter((item) => isOwnedOrStarter(item, owned)).length,
		total: candidates.length
	};
}
