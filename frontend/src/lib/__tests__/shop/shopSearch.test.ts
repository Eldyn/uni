import { describe, expect, it } from "vitest";
import {
	foldText,
	matchesQuery,
	searchEntries,
	sortItems,
	type SearchEntry
} from "$lib/shop/shopSearch";
import type { CatalogueItem } from "$lib/avatar/types";
import type { RuleSetItem } from "$lib/shop/rules";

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

function makeRule(id: string, order: number, price = 100): RuleSetItem {
	return {
		id: `uni:${id}`,
		name: id,
		mods: ["uni:mod"],
		requires_mods: [],
		rarity: "common",
		price,
		starter: false,
		hidden: false,
		unlisted: false,
		order
	};
}

function itemEntry(item: CatalogueItem): SearchEntry {
	return { kind: "item", item };
}

function ruleEntry(item: RuleSetItem): SearchEntry {
	return { kind: "rule", item };
}

function nameOf(entry: SearchEntry): string {
	return entry.item.name;
}

function ids(entries: SearchEntry[]): string[] {
	return entries.map((entry) => entry.item.id);
}

function run(entries: SearchEntry[], overrides: Partial<Parameters<typeof searchEntries>[1]> = {}) {
	return searchEntries(entries, {
		query: "",
		type: "all",
		sort: "popular",
		popularOrder: [],
		nowMs: NOW,
		nameOf,
		...overrides
	});
}

describe("foldText", () => {
	it("strips accents, lower-cases and trims", () => {
		expect(foldText("  Élan ")).toBe("elan");
	});
});

describe("matchesQuery", () => {
	it("matches accent-insensitive substrings", () => {
		expect(matchesQuery("Élan Vital", "e")).toBe(true);
	});

	it("matches everything for a blank query", () => {
		expect(matchesQuery("Élan", "  ")).toBe(true);
	});

	it("rejects a missing substring", () => {
		expect(matchesQuery("Élan", "zzz")).toBe(false);
	});
});

describe("searchEntries filtering", () => {
	const eyes = makeItem("eyes", { slot: "eyes" });
	const hat = makeItem("hat", { slot: "mouth" });
	const rule = makeRule("rules_party", 1);
	const entries = [itemEntry(eyes), itemEntry(hat), ruleEntry(rule)];

	it("keeps every entry for type all", () => {
		expect(ids(run(entries, { sort: "newest" }))).toHaveLength(3);
	});

	it("keeps only rule entries for type rules", () => {
		expect(ids(run(entries, { type: "rules" }))).toEqual([rule.id]);
	});

	it("keeps only items of the given type", () => {
		expect(ids(run(entries, { type: "mouth" }))).toEqual([hat.id]);
	});

	it("filters by the folded name", () => {
		expect(ids(run(entries, { query: "HAT" }))).toEqual([hat.id]);
	});
});

describe("searchEntries sorting", () => {
	it("sorts by effective price and uses the sale price inside the window", () => {
		const cheap = makeItem("cheap", { price: 50 });
		const pricey = makeItem("pricey", { price: 300 });
		const discounted = makeItem("discounted", {
			price: 500,
			sale: { price: 10, from: isoDaysAgo(1), until: new Date(NOW + DAY_MS).toISOString() }
		});
		const entries = [itemEntry(pricey), itemEntry(cheap), itemEntry(discounted)];
		expect(ids(run(entries, { sort: "priceAsc" }))).toEqual([discounted.id, cheap.id, pricey.id]);
		expect(ids(run(entries, { sort: "priceDesc" }))).toEqual([pricey.id, cheap.id, discounted.id]);
	});

	it("sorts newest first, undated items then rule sets last by order", () => {
		const older = makeItem("older", { added: isoDaysAgo(10) });
		const newer = makeItem("newer", { added: isoDaysAgo(1) });
		const undated = makeItem("undated");
		const ruleLate = makeRule("late", 2);
		const ruleEarly = makeRule("early", 1);
		const entries = [
			ruleEntry(ruleLate),
			itemEntry(undated),
			itemEntry(older),
			ruleEntry(ruleEarly),
			itemEntry(newer)
		];
		expect(ids(run(entries, { sort: "newest" }))).toEqual([
			newer.id,
			older.id,
			undated.id,
			ruleEarly.id,
			ruleLate.id
		]);
	});

	it("sorts popular by rank with unranked last", () => {
		const first = makeItem("first");
		const second = makeItem("second");
		const unranked = makeItem("unranked");
		const entries = [itemEntry(unranked), itemEntry(second), itemEntry(first)];
		expect(ids(run(entries, { popularOrder: [first.id, second.id] }))).toEqual([
			first.id,
			second.id,
			unranked.id
		]);
	});

	it("breaks ties by folded name then id", () => {
		const zed = makeItem("zed", { name: "Zed" });
		const apple = makeItem("apple", { name: "Élan" });
		const dupeB = makeItem("b", { name: "Same" });
		const dupeA = makeItem("a", { name: "Same" });
		const entries = [itemEntry(zed), itemEntry(dupeB), itemEntry(apple), itemEntry(dupeA)];
		expect(ids(run(entries, { sort: "priceAsc" }))).toEqual([apple.id, dupeA.id, dupeB.id, zed.id]);
	});
});

describe("sortItems", () => {
	it("sorts catalogue items without entries", () => {
		const cheap = makeItem("cheap", { price: 1 });
		const pricey = makeItem("pricey", { price: 9 });
		expect(sortItems([pricey, cheap], "priceAsc", [], NOW).map((item) => item.id)).toEqual([
			cheap.id,
			pricey.id
		]);
	});
});
