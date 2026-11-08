import { describe, expect, it } from "vitest";
import {
	buildFeedItems,
	buildHeroEntries,
	buildHomeRows,
	buildTypeItems,
	listedShopTypes,
	shopVisibleItems
} from "$lib/shop/shopRows";
import type { Catalogue, CatalogueItem, Curation } from "$lib/avatar/types";
import type { RuleSetItem } from "$lib/shop/rules";
import type { HeroEntry } from "$lib/shop/shopRows";

const NOW = Date.parse("2026-10-26T00:00:00Z");
const DAY_MS = 24 * 60 * 60 * 1000;

function isoDaysAgo(days: number): string {
	return new Date(NOW - days * DAY_MS).toISOString();
}

function makeItem(id: string, overrides: Partial<CatalogueItem> = {}): CatalogueItem {
	return {
		id: `uni:${id}`,
		slot: "eyes",
		name: id,
		asset: { kind: "strip", path: "x.png" },
		regions: 0,
		rarity: "common",
		price: 100,
		...overrides
	};
}

function makeCatalogue(items: CatalogueItem[], curation?: Partial<Curation>): Catalogue {
	return {
		version: 1,
		shape_sockets: {},
		palettes: [],
		items,
		curation: { hero: [], rows: [], ...curation }
	};
}

function ids(items: readonly { id: string }[]): string[] {
	return items.map((item) => item.id);
}

function makeRule(id: string, overrides: Partial<RuleSetItem> = {}): RuleSetItem {
	return {
		id: `uni:${id}`,
		name: id,
		mods: ["progressive"],
		requires_mods: [],
		rarity: "rare",
		price: 250,
		starter: false,
		hidden: false,
		unlisted: false,
		order: 1,
		...overrides
	};
}

function entryIds(entries: HeroEntry[]): string[] {
	return entries.map((entry) => entry.item.id);
}

function sale(price: number): CatalogueItem["sale"] {
	return { price, from: isoDaysAgo(1), until: new Date(NOW + DAY_MS).toISOString() };
}

describe("buildHomeRows", () => {
	const fresh = makeItem("fresh", { added: isoDaysAgo(2) });
	const discounted = makeItem("discounted", { sale: sale(50) });
	const card = makeItem("card", { slot: "card_face" });
	const mat = makeItem("mat", { slot: "playmat" });
	const visible = [fresh, discounted, card, mat];

	it("orders new, sale, themed, popular, then one row per type", () => {
		const catalogue = makeCatalogue(visible, {
			rows: [{ title: "Spooky", itemIds: [card.id] }]
		});
		const rows = buildHomeRows({
			catalogue,
			visible,
			visibleRules: [],
			popularOrder: [mat.id],
			nowMs: NOW,
			perRow: 10
		});
		expect(rows.map((row) => row.id)).toEqual([
			"new",
			"sale",
			"theme-0",
			"popular",
			"type-avatar",
			"type-cards",
			"type-board"
		]);
		expect(rows[0].feed).toBe("new");
		expect(rows[1].feed).toBe("sale");
		expect(rows[2].title).toEqual({ kind: "literal", text: "Spooky" });
		expect(rows[0].title).toMatchObject({ kind: "message", key: "shop_row_new" });
		expect(rows[4].type).toBe("avatar");
		expect(rows[4].title).toMatchObject({ kind: "message", key: "shop_type_avatar" });
	});

	it("omits the sale row when no sale is active", () => {
		const rows = buildHomeRows({
			catalogue: makeCatalogue([fresh]),
			visible: [fresh],
			visibleRules: [],
			popularOrder: [],
			nowMs: NOW,
			perRow: 10
		});
		expect(rows.map((row) => row.id)).not.toContain("sale");
	});

	it("omits a themed row whose window has ended", () => {
		const catalogue = makeCatalogue(visible, {
			rows: [{ title: "Old", itemIds: [card.id], until: isoDaysAgo(1) }]
		});
		const rows = buildHomeRows({
			catalogue,
			visible,
			visibleRules: [],
			popularOrder: [],
			nowMs: NOW,
			perRow: 10
		});
		expect(rows.map((row) => row.id)).not.toContain("theme-0");
	});

	it("omits a themed row whose window has not started", () => {
		const catalogue = makeCatalogue(visible, {
			rows: [{ title: "Soon", itemIds: [card.id], from: new Date(NOW + DAY_MS).toISOString() }]
		});
		const rows = buildHomeRows({
			catalogue,
			visible,
			visibleRules: [],
			popularOrder: [],
			nowMs: NOW,
			perRow: 10
		});
		expect(rows.map((row) => row.id)).not.toContain("theme-0");
	});

	it("omits a themed row whose from or until cannot be parsed", () => {
		const badFrom = makeCatalogue(visible, {
			rows: [{ title: "Bad", itemIds: [card.id], from: "soon" }]
		});
		const badUntil = makeCatalogue(visible, {
			rows: [{ title: "Bad", itemIds: [card.id], until: "later" }]
		});
		[badFrom, badUntil].forEach((catalogue) => {
			const rows = buildHomeRows({
				catalogue,
				visible,
				visibleRules: [],
				popularOrder: [],
				nowMs: NOW,
				perRow: 10
			});
			expect(rows.map((row) => row.id)).not.toContain("theme-0");
		});
	});

	it("skips unknown ids and omits a row left empty", () => {
		const catalogue = makeCatalogue(visible, {
			rows: [
				{ title: "Mixed", itemIds: ["uni:ghost", card.id] },
				{ title: "Ghosts", itemIds: ["uni:ghost"] }
			]
		});
		const rows = buildHomeRows({
			catalogue,
			visible,
			visibleRules: [],
			popularOrder: [],
			nowMs: NOW,
			perRow: 10
		});
		const mixed = rows.find((row) => row.id === "theme-0");
		expect(ids(mixed?.items ?? [])).toEqual([card.id]);
		expect(rows.map((row) => row.id)).not.toContain("theme-1");
	});

	it("caps every row at perRow", () => {
		const many = [1, 2, 3, 4].map((n) => makeItem(`n${n}`, { added: isoDaysAgo(n) }));
		const rows = buildHomeRows({
			catalogue: makeCatalogue(many),
			visible: many,
			visibleRules: [],
			popularOrder: [],
			nowMs: NOW,
			perRow: 2
		});
		for (const row of rows) expect(row.items.length).toBeLessThanOrEqual(2);
		expect(rows.find((row) => row.id === "new")?.items).toHaveLength(2);
	});

	it("emits no row for the rules type", () => {
		const rows = buildHomeRows({
			catalogue: makeCatalogue(visible),
			visible,
			visibleRules: [],
			popularOrder: [],
			nowMs: NOW,
			perRow: 10
		});
		expect(rows.map((row) => row.id)).not.toContain("type-rules");
	});
});

describe("buildHeroEntries", () => {
	it("returns nothing for an empty shop", () => {
		expect(buildHeroEntries(makeCatalogue([]), [], [], 3)).toEqual([]);
	});

	it("returns the single visible item", () => {
		const only = makeItem("only");
		expect(entryIds(buildHeroEntries(makeCatalogue([only]), [only], [], 3))).toEqual([only.id]);
	});

	it("returns both items of a two-item shop without padding or duplicates", () => {
		const first = makeItem("first");
		const second = makeItem("second", { slot: "set" });
		const catalogue = makeCatalogue([first, second], { hero: [second.id] });
		expect(entryIds(buildHeroEntries(catalogue, [first, second], [], 5))).toEqual([
			second.id,
			first.id
		]);
	});

	it("puts curated ids first, then sets and non-avatar types, then the rest", () => {
		const plain = makeItem("plain");
		const set = makeItem("set", { slot: "set" });
		const mat = makeItem("mat", { slot: "playmat" });
		const curated = makeItem("curated");
		const visible = [plain, set, mat, curated];
		const catalogue = makeCatalogue(visible, {
			hero: ["uni:ghost", curated.id]
		});
		expect(entryIds(buildHeroEntries(catalogue, visible, [], 3))).toEqual([
			curated.id,
			set.id,
			mat.id
		]);
		expect(entryIds(buildHeroEntries(catalogue, visible, [], 4))).toEqual([
			curated.id,
			set.id,
			mat.id,
			plain.id
		]);
	});

	it("skips a curated id that is not visible", () => {
		const shown = makeItem("shown");
		const hidden = makeItem("hidden");
		const catalogue = makeCatalogue([shown, hidden], { hero: [hidden.id] });
		expect(entryIds(buildHeroEntries(catalogue, [shown], [], 2))).toEqual([shown.id]);
	});

	it("tags item entries as items", () => {
		const only = makeItem("only");
		const [entry] = buildHeroEntries(makeCatalogue([only], { hero: [only.id] }), [only], [], 1);
		expect(entry).toEqual({ kind: "item", item: only });
	});

	it("resolves a curated rule-set id to a rule entry", () => {
		const plain = makeItem("plain");
		const party = makeRule("rules_party");
		const catalogue = makeCatalogue([plain], { hero: [party.id, plain.id] });
		const entries = buildHeroEntries(catalogue, [plain], [party], 5);
		expect(entries).toEqual([
			{ kind: "rule", item: party },
			{ kind: "item", item: plain }
		]);
	});

	it("prefers a visible item over a rule set with the same id", () => {
		const twin = makeItem("twin");
		const twinRule = makeRule("twin");
		const catalogue = makeCatalogue([twin], { hero: [twin.id] });
		expect(buildHeroEntries(catalogue, [twin], [twinRule], 5)).toEqual([
			{ kind: "item", item: twin }
		]);
	});

	it("skips unknown ids and rule sets that are not visible", () => {
		const plain = makeItem("plain");
		const hiddenRule = makeRule("rules_hidden", { hidden: true });
		const catalogue = makeCatalogue([plain], { hero: ["uni:ghost", hiddenRule.id] });
		expect(entryIds(buildHeroEntries(catalogue, [plain], [], 5))).toEqual([plain.id]);
	});

	it("never fills the hero with rule sets that are not curated", () => {
		const plain = makeItem("plain");
		const party = makeRule("rules_party");
		const catalogue = makeCatalogue([plain]);
		expect(entryIds(buildHeroEntries(catalogue, [plain], [party], 5))).toEqual([plain.id]);
	});

	it("respects the limit across mixed entries", () => {
		const plain = makeItem("plain");
		const party = makeRule("rules_party");
		const chaos = makeRule("rules_chaos");
		const catalogue = makeCatalogue([plain], { hero: [party.id, chaos.id, plain.id] });
		expect(entryIds(buildHeroEntries(catalogue, [plain], [party, chaos], 2))).toEqual([
			party.id,
			chaos.id
		]);
	});
});

describe("buildFeedItems", () => {
	const input = (visible: CatalogueItem[], extra = {}) => ({
		visible,
		popularOrder: [],
		wishlist: new Set<string>(),
		nowMs: NOW,
		...extra
	});

	it("sorts new items by newest added first and keeps only new items", () => {
		const older = makeItem("older", { added: isoDaysAgo(10) });
		const newer = makeItem("newer", { added: isoDaysAgo(1) });
		const stale = makeItem("stale", { added: isoDaysAgo(90) });
		const never = makeItem("never");
		const result = buildFeedItems("new", input([older, stale, never, newer]));
		expect(ids(result)).toEqual([newer.id, older.id]);
	});

	it("lists active sales with the biggest discount first", () => {
		const small = makeItem("small", { sale: sale(90) });
		const big = makeItem("big", { sale: sale(20) });
		const none = makeItem("none");
		expect(ids(buildFeedItems("sale", input([small, none, big])))).toEqual([big.id, small.id]);
	});

	it("sorts cheapest by effective price", () => {
		const mid = makeItem("mid", { price: 60 });
		const discounted = makeItem("discounted", { price: 200, sale: sale(10) });
		const high = makeItem("high", { price: 300 });
		expect(ids(buildFeedItems("cheapest", input([high, mid, discounted])))).toEqual([
			discounted.id,
			mid.id,
			high.id
		]);
	});

	it("orders popular by rank with unranked items last in catalogue order", () => {
		const a = makeItem("a");
		const b = makeItem("b");
		const c = makeItem("c");
		const d = makeItem("d");
		const result = buildFeedItems("popular", input([a, b, c, d], { popularOrder: [c.id, a.id] }));
		expect(ids(result)).toEqual([c.id, a.id, b.id, d.id]);
	});

	it("lists wishlisted items", () => {
		const a = makeItem("a");
		const b = makeItem("b");
		const result = buildFeedItems("wishlist", input([a, b], { wishlist: new Set([b.id]) }));
		expect(ids(result)).toEqual([b.id]);
	});

	it("lists everything on home", () => {
		const a = makeItem("a");
		const b = makeItem("b");
		expect(ids(buildFeedItems("home", input([a, b])))).toEqual([a.id, b.id]);
	});
});

describe("buildTypeItems", () => {
	it("keeps the items of the type and sorts by rarity then name", () => {
		const epic = makeItem("zed", { rarity: "epic" });
		const common = makeItem("alpha", { rarity: "common" });
		const card = makeItem("card", { slot: "card_face" });
		expect(ids(buildTypeItems("avatar", [epic, card, common]))).toEqual([common.id, epic.id]);
		expect(ids(buildTypeItems("cards", [epic, card, common]))).toEqual([card.id]);
		expect(buildTypeItems("rules", [epic, card])).toEqual([]);
	});
});

describe("buildHomeRows rules row", () => {
	const fresh = makeItem("fresh", { added: isoDaysAgo(2) });
	const mat = makeItem("mat", { slot: "playmat" });
	const visible = [fresh, mat];
	const party = makeRule("rules_party");
	const chaos = makeRule("rules_chaos");

	it("places the rules row after Popular and before the type rows", () => {
		const rows = buildHomeRows({
			catalogue: makeCatalogue(visible),
			visible,
			visibleRules: [party, chaos],
			popularOrder: [mat.id],
			nowMs: NOW,
			perRow: 10
		});
		expect(rows.map((row) => row.id)).toEqual([
			"new",
			"popular",
			"rules",
			"type-avatar",
			"type-board"
		]);
		const rulesRow = rows.find((row) => row.id === "rules");
		expect(rulesRow?.type).toBe("rules");
		expect(rulesRow?.feed).toBeUndefined();
		expect(rulesRow?.title).toEqual({
			kind: "message",
			key: "shop_row_rules",
			fallback: "Rule sets"
		});
		expect(rulesRow?.items).toEqual([party, chaos]);
	});

	it("adds no rules row without visible rule sets", () => {
		const rows = buildHomeRows({
			catalogue: makeCatalogue(visible),
			visible,
			visibleRules: [],
			popularOrder: [],
			nowMs: NOW,
			perRow: 10
		});
		expect(rows.map((row) => row.id)).not.toContain("rules");
	});

	it("caps the rules row at perRow", () => {
		const rows = buildHomeRows({
			catalogue: makeCatalogue(visible),
			visible,
			visibleRules: [party, chaos],
			popularOrder: [],
			nowMs: NOW,
			perRow: 1
		});
		expect(rows.find((row) => row.id === "rules")?.items).toEqual([party]);
	});
});

describe("type rows and tiles", () => {
	const eyes = makeItem("eyes");
	const backdrop = makeItem("backdrop", { slot: "background" });
	const fx = makeItem("spark", { slot: "fx_draw" });

	function typeRowIds(visible: CatalogueItem[]): string[] {
		return buildHomeRows({
			catalogue: makeCatalogue(visible),
			visible,
			visibleRules: [],
			popularOrder: [],
			nowMs: NOW,
			perRow: 10
		})
			.filter((row) => row.type !== undefined)
			.map((row) => row.id);
	}

	it("shows no background row while no background item is visible", () => {
		expect(typeRowIds([eyes])).toEqual(["type-avatar"]);
		expect(typeRowIds([eyes, backdrop])).toEqual(["type-avatar", "type-background"]);
	});

	it("never lists an fx item in a type row", () => {
		const rows = buildHomeRows({
			catalogue: makeCatalogue([eyes, fx]),
			visible: [eyes, fx],
			visibleRules: [],
			popularOrder: [],
			nowMs: NOW,
			perRow: 10
		});
		expect(rows.flatMap((row) => ids(row.items))).not.toContain(fx.id);
	});

	it("lists the launch tiles always and Background and Rules only with content", () => {
		expect(listedShopTypes([], 0)).toEqual(["avatar", "cards", "board"]);
		expect(listedShopTypes([eyes, backdrop, fx], 0)).toEqual([
			"avatar",
			"cards",
			"board",
			"background"
		]);
		expect(listedShopTypes([], 2)).toEqual(["avatar", "cards", "board", "rules"]);
	});
});

describe("shopVisibleItems", () => {
	it("never lists an fx item, even new, on sale or owned", () => {
		const fx = makeItem("spark", { slot: "fx_win", added: isoDaysAgo(1), sale: sale(50) });
		expect(shopVisibleItems([fx], new Set([fx.id]), NOW)).toEqual([]);
	});

	const buyable = makeItem("buyable");
	const starter = makeItem("starter", { starter: true, price: 0 });
	const hidden = makeItem("hidden", { hidden: true });
	const unlisted = makeItem("unlisted", { unlisted: true });
	const expired = makeItem("expired", { available_until: isoDaysAgo(1) });
	const secret = { ...makeItem("secret"), secret: { hint: "find me" } } as CatalogueItem;
	const all = [buyable, starter, hidden, unlisted, expired, secret];

	it("keeps only items for sale now", () => {
		expect(ids(shopVisibleItems(all, new Set(), NOW))).toEqual(["uni:buyable"]);
	});

	it("keeps an owned item whose window has closed", () => {
		expect(ids(shopVisibleItems(all, new Set(["uni:expired"]), NOW))).toEqual([
			"uni:buyable",
			"uni:expired"
		]);
	});

	it("never lists starter, hidden, unlisted or secret items, even when owned", () => {
		const owned = new Set(["uni:starter", "uni:hidden", "uni:unlisted", "uni:secret"]);
		expect(ids(shopVisibleItems(all, owned, NOW))).toEqual(["uni:buyable"]);
	});
});
