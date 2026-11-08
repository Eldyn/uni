/**
 * @file shopSearch.ts
 * @brief Pure search, filter and sort logic for the shop search results.
 */

import { effectivePrice } from "$lib/avatar/catalogue";
import type { CatalogueItem } from "$lib/avatar/types";
import { shopTypeOf, type ShopType } from "./itemTypes";
import type { RuleSetItem } from "./rules";

export type ShopSort = "popular" | "newest" | "priceAsc" | "priceDesc";

export type SearchEntry =
	{ kind: "item"; item: CatalogueItem } | { kind: "rule"; item: RuleSetItem };

export type SearchOptions = {
	query: string;
	type: ShopType | "all";
	sort: ShopSort;
	popularOrder: string[];
	nowMs: number;
	nameOf: (entry: SearchEntry) => string;
};

type Sortable = { id: string; name: string; sortKey: number };

const UNDATED_ITEM_KEY = Number.MAX_SAFE_INTEGER - 1;
const RULE_KEY_BASE = Number.MAX_SAFE_INTEGER;

/** Lower case, accent-free and trimmed, for accent-insensitive matching. */
export function foldText(text: string): string {
	return text.normalize("NFD").replace(/\p{M}/gu, "").toLowerCase().trim();
}

export function matchesQuery(name: string, query: string): boolean {
	const folded = foldText(query);
	return folded === "" || foldText(name).includes(folded);
}

function popularRank(id: string, popularOrder: string[]): number {
	const index = popularOrder.indexOf(id);
	return index === -1 ? popularOrder.length : index;
}

function addedKey(item: CatalogueItem): number {
	const addedMs = item.added ? Date.parse(item.added) : Number.NaN;
	return Number.isNaN(addedMs) ? UNDATED_ITEM_KEY : -addedMs;
}

function entryPrice(entry: SearchEntry, nowMs: number): number {
	return entry.kind === "item" ? effectivePrice(entry.item, nowMs) : entry.item.price;
}

/** Ascending sort key; rule sets rank after every catalogue item. */
function sortKey(
	entry: SearchEntry,
	sort: ShopSort,
	popularOrder: string[],
	nowMs: number
): number {
	switch (sort) {
		case "popular":
			return popularRank(entry.item.id, popularOrder);
		case "priceAsc":
			return entryPrice(entry, nowMs);
		case "priceDesc":
			return -entryPrice(entry, nowMs);
		case "newest":
			return entry.kind === "rule" ? RULE_KEY_BASE + entry.item.order : addedKey(entry.item);
	}
}

function compareSortable(a: Sortable, b: Sortable): number {
	return (
		a.sortKey - b.sortKey ||
		foldText(a.name).localeCompare(foldText(b.name)) ||
		a.id.localeCompare(b.id)
	);
}

function sortEntries(
	entries: SearchEntry[],
	opts: Pick<SearchOptions, "sort" | "popularOrder" | "nowMs" | "nameOf">
): SearchEntry[] {
	return entries
		.map((entry) => ({
			entry,
			id: entry.item.id,
			name: opts.nameOf(entry),
			sortKey: sortKey(entry, opts.sort, opts.popularOrder, opts.nowMs)
		}))
		.sort(compareSortable)
		.map(({ entry }) => entry);
}

function matchesType(entry: SearchEntry, type: ShopType | "all"): boolean {
	if (type === "all") return true;
	const entryType = entry.kind === "rule" ? "rules" : shopTypeOf(entry.item);
	return entryType === type;
}

export function searchEntries(entries: SearchEntry[], opts: SearchOptions): SearchEntry[] {
	const matching = entries.filter(
		(entry) => matchesType(entry, opts.type) && matchesQuery(opts.nameOf(entry), opts.query)
	);
	return sortEntries(matching, opts);
}

export function sortItems(
	items: CatalogueItem[],
	sort: ShopSort,
	popularOrder: string[],
	nowMs: number
): CatalogueItem[] {
	const entries: SearchEntry[] = items.map((item) => ({ kind: "item", item }));
	const sorted = sortEntries(entries, {
		sort,
		popularOrder,
		nowMs,
		nameOf: (entry) => entry.item.name
	});
	return sorted.map((entry) => entry.item as CatalogueItem);
}
