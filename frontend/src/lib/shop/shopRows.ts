/**
 * @file shopRows.ts
 * @brief Pure builders for the Shop home: hero picks, shelf rows, feed lists
 * and per-type lists. Callers pass the already filtered visible items.
 */

import { activeSale, effectivePrice, isNew } from "$lib/avatar/catalogue";
import { isFxSlot, type Catalogue, type CatalogueItem } from "$lib/avatar/types";
import type { ShopFeed } from "$stores/shopSpace.svelte";
import { SHOP_TYPES, SHOP_TYPE_META, shopTypeOf, type ShopType } from "./itemTypes";
import { compareRarity } from "./rarity";
import type { RuleSetItem } from "./rules";
import { isBuyableNow } from "./shopBackend";

export type ShelfRowTitle =
	{ kind: "message"; key: string; fallback: string } | { kind: "literal"; text: string };

export type ShelfRowSpec<T = CatalogueItem> = {
	id: string;
	title: ShelfRowTitle;
	items: T[];
	feed?: ShopFeed;
	type?: ShopType;
};

export const RULES_ROW_ID = "rules";

/** The Home shelf of rule sets; its See all opens the Rules type grid. */
export type RulesRowSpec = ShelfRowSpec<RuleSetItem> & { id: typeof RULES_ROW_ID; type: "rules" };

/** One Home shelf: a row of catalogue items or the rules row. */
export type HomeRowSpec = ShelfRowSpec | RulesRowSpec;

export function isRulesRow(row: HomeRowSpec): row is RulesRowSpec {
	return row.id === RULES_ROW_ID;
}

/** One hero tile: a catalogue item or a rule set. */
export type HeroEntry = { kind: "item"; item: CatalogueItem } | { kind: "rule"; item: RuleSetItem };

export type HomeRowsInput = {
	catalogue: Catalogue;
	visible: CatalogueItem[];
	/** The rule sets the shop may list, in shelf order. */
	visibleRules: RuleSetItem[];
	popularOrder: string[];
	nowMs: number;
	perRow: number;
};

export type FeedInput = {
	visible: CatalogueItem[];
	popularOrder: string[];
	wishlist: ReadonlySet<string>;
	nowMs: number;
};

/** Whether the item carries a secret hint; secret items never show in the shop. */
function isSecret(item: CatalogueItem): boolean {
	return item.secret != null;
}

/**
 * The items the shop may list: for sale now or owned, and never a starter,
 * hidden, unlisted, secret or effect item (effects are not sold in v1).
 */
export function shopVisibleItems(
	items: readonly CatalogueItem[],
	owned: ReadonlySet<string>,
	nowMs: number
): CatalogueItem[] {
	return items.filter(
		(item) =>
			(isBuyableNow(item, nowMs) || owned.has(item.id)) &&
			item.starter !== true &&
			item.hidden !== true &&
			item.unlisted !== true &&
			!isSecret(item) &&
			!isFxSlot(item.slot)
	);
}

function addedMs(item: CatalogueItem): number {
	return item.added ? Date.parse(item.added) : 0;
}

function isWindowOpen(row: { from?: string; until?: string }, nowMs: number): boolean {
	if (row.from) {
		const fromMs = Date.parse(row.from);
		if (Number.isNaN(fromMs) || nowMs < fromMs) return false;
	}
	if (row.until) {
		const untilMs = Date.parse(row.until);
		if (Number.isNaN(untilMs) || nowMs >= untilMs) return false;
	}
	return true;
}

/**
 * The hero picks: curated ids first (a visible item, else a visible rule set;
 * unknown ids are skipped), then sets and table items, then the rest. Only a
 * curated id puts a rule set in the hero.
 */
export function buildHeroEntries(
	catalogue: Catalogue,
	visible: CatalogueItem[],
	visibleRules: RuleSetItem[],
	limit: number
): HeroEntry[] {
	const picked: HeroEntry[] = [];
	const push = (entry: HeroEntry | undefined): void => {
		if (!entry || picked.length >= limit) return;
		if (picked.some((pick) => pick.item.id === entry.item.id)) return;
		picked.push(entry);
	};
	const itemEntry = (item: CatalogueItem): HeroEntry => ({ kind: "item", item });

	for (const id of catalogue.curation.hero) {
		const item = visible.find((candidate) => candidate.id === id);
		const rule = visibleRules.find((candidate) => candidate.id === id);
		push(item ? itemEntry(item) : rule ? { kind: "rule", item: rule } : undefined);
	}
	for (const item of visible) {
		if (item.slot === "set" || shopTypeOf(item) !== "avatar") push(itemEntry(item));
	}
	for (const item of visible) {
		push(itemEntry(item));
	}
	return picked;
}

function popularItems(visible: CatalogueItem[], popularOrder: string[]): CatalogueItem[] {
	const rank = new Map(popularOrder.map((id, index) => [id, index]));
	const unranked = popularOrder.length;
	return visible
		.map((item, index) => ({ item, index }))
		.sort(
			(a, b) =>
				(rank.get(a.item.id) ?? unranked) - (rank.get(b.item.id) ?? unranked) || a.index - b.index
		)
		.map(({ item }) => item);
}

/** The items a feed lists, in feed order. */
export function buildFeedItems(feed: ShopFeed, input: FeedInput): CatalogueItem[] {
	const { visible, popularOrder, wishlist, nowMs } = input;
	switch (feed) {
		case "new":
			return visible.filter((item) => isNew(item, nowMs)).sort((a, b) => addedMs(b) - addedMs(a));
		case "sale":
			return visible
				.filter((item) => activeSale(item, nowMs))
				.sort(
					(a, b) =>
						(activeSale(b, nowMs)?.percentOff ?? 0) - (activeSale(a, nowMs)?.percentOff ?? 0)
				);
		case "cheapest":
			return [...visible].sort((a, b) => effectivePrice(a, nowMs) - effectivePrice(b, nowMs));
		case "popular":
			return popularItems(visible, popularOrder);
		case "wishlist":
			return visible.filter((item) => wishlist.has(item.id));
		case "home":
			return [...visible];
	}
}

/** The items of one type, lowest rarity first, then by name. */
export function buildTypeItems(type: ShopType, visible: CatalogueItem[]): CatalogueItem[] {
	return visible
		.filter((item) => shopTypeOf(item) === type)
		.sort((a, b) => compareRarity(a.rarity, b.rarity) || a.name.localeCompare(b.name));
}

/** Types whose tile waits for content; the launch types always show a tile. */
const TILE_NEEDS_CONTENT: ReadonlySet<ShopType> = new Set(["background", "rules"]);

/**
 * The types that get a tile: Avatar, Cards and Board always; Background once
 * an item of it is visible; Rules once a rule set is for sale.
 */
export function listedShopTypes(visible: CatalogueItem[], ruleCount: number): ShopType[] {
	return SHOP_TYPES.filter((type) => {
		if (!TILE_NEEDS_CONTENT.has(type)) return true;
		if (type === "rules") return ruleCount > 0;
		return visible.some((item) => shopTypeOf(item) === type);
	});
}

/** The home shelves: new, sale, themed, popular, rules, then one per type. */
export function buildHomeRows(input: HomeRowsInput): HomeRowSpec[] {
	const { catalogue, visible, visibleRules, popularOrder, nowMs, perRow } = input;
	const feedInput: FeedInput = { visible, popularOrder, wishlist: new Set(), nowMs };
	const rows: HomeRowSpec[] = [];
	const addRow = (spec: ShelfRowSpec): void => {
		if (spec.items.length > 0) rows.push({ ...spec, items: spec.items.slice(0, perRow) });
	};

	addRow({
		id: "new",
		title: { kind: "message", key: "shop_row_new", fallback: "New" },
		items: buildFeedItems("new", feedInput),
		feed: "new"
	});
	addRow({
		id: "sale",
		title: { kind: "message", key: "shop_row_sale", fallback: "On sale" },
		items: buildFeedItems("sale", feedInput),
		feed: "sale"
	});
	catalogue.curation.rows.forEach((row, index) => {
		if (!isWindowOpen(row, nowMs)) return;
		const items = row.itemIds
			.map((id) => visible.find((item) => item.id === id))
			.filter((item): item is CatalogueItem => item !== undefined);
		addRow({ id: `theme-${index}`, title: { kind: "literal", text: row.title }, items });
	});
	const ranked = new Set(popularOrder);
	addRow({
		id: "popular",
		title: { kind: "message", key: "shop_row_popular", fallback: "Popular" },
		items: buildFeedItems("popular", feedInput).filter((item) => ranked.has(item.id)),
		feed: "popular"
	});
	if (visibleRules.length > 0) {
		rows.push({
			id: RULES_ROW_ID,
			title: { kind: "message", key: "shop_row_rules", fallback: "Rule sets" },
			items: visibleRules.slice(0, perRow),
			type: "rules"
		});
	}
	for (const type of SHOP_TYPES) {
		const { labelKey, fallback } = SHOP_TYPE_META[type];
		addRow({
			id: `type-${type}`,
			title: { kind: "message", key: labelKey, fallback },
			items: buildTypeItems(type, visible),
			type
		});
	}
	return rows;
}
