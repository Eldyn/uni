import { describe, expect, it } from "vitest";
import { activeSale, effectivePrice, getCatalogue, isNew } from "$lib/avatar/catalogue";
import { parseCatalogue } from "$lib/avatar/catalogueSchema";
import type { CatalogueItem } from "$lib/avatar/types";

const DAY_MS = 24 * 60 * 60 * 1000;
const NOW_MS = Date.parse("2026-06-15T00:00:00Z");

function itemWith(overrides: Partial<CatalogueItem>): CatalogueItem {
	return {
		id: "uni:eyes_wide",
		slot: "eyes",
		name: "Wide",
		asset: { kind: "strip", path: "eyes/uni_eyes_wide.png" },
		regions: 1,
		rarity: "common",
		price: 100,
		...overrides
	};
}

function daysAgo(days: number): string {
	return new Date(NOW_MS - days * DAY_MS).toISOString();
}

const SALE = { price: 60, from: "2026-06-10T00:00:00Z", until: "2026-06-20T00:00:00Z" };

describe("isNew", () => {
	it("is true for an item added 29 days ago", () => {
		expect(isNew(itemWith({ added: daysAgo(29) }), NOW_MS)).toBe(true);
	});

	it("is false for an item added 31 days ago", () => {
		expect(isNew(itemWith({ added: daysAgo(31) }), NOW_MS)).toBe(false);
	});

	it("is false when the item has no added date", () => {
		expect(isNew(itemWith({}), NOW_MS)).toBe(false);
	});
});

describe("activeSale", () => {
	it("returns the sale price and percent off inside the window", () => {
		expect(activeSale(itemWith({ sale: SALE }), NOW_MS)).toEqual({ price: 60, percentOff: 40 });
	});

	it("is null before the window opens", () => {
		const sale = { ...SALE, from: "2026-06-16T00:00:00Z" };
		expect(activeSale(itemWith({ sale }), NOW_MS)).toBeNull();
	});

	it("is null at the exclusive end of the window", () => {
		const sale = { ...SALE, until: "2026-06-15T00:00:00Z" };
		expect(activeSale(itemWith({ sale }), NOW_MS)).toBeNull();
	});

	it("is null when the item has no sale", () => {
		expect(activeSale(itemWith({}), NOW_MS)).toBeNull();
	});
});

describe("effectivePrice", () => {
	it("is the sale price inside the window", () => {
		expect(effectivePrice(itemWith({ sale: SALE }), NOW_MS)).toBe(60);
	});

	it("is the list price outside the window", () => {
		const sale = { ...SALE, until: "2026-06-12T00:00:00Z" };
		expect(effectivePrice(itemWith({ sale }), NOW_MS)).toBe(100);
		expect(effectivePrice(itemWith({}), NOW_MS)).toBe(100);
	});
});

function validCatalogue(): Record<string, unknown> {
	const starter = (id: string, slot: string) => ({
		id,
		slot,
		name: id,
		asset: { kind: "strip", path: `${slot}/${id}.png` },
		regions: 1,
		rarity: "common",
		price: 0,
		starter: true
	});
	return {
		version: 1,
		shape_sockets: {
			"uni:round": {
				eyes: [0, 0],
				mouth: [0, 10],
				head_top: [0, -20],
				body_center: [0, 40]
			}
		},
		palettes: [
			{
				id: "basic",
				name: "Basic",
				price: 0,
				starter: true,
				swatches: [{ id: "basic:red", hex: "#e84a4a" }]
			}
		],
		items: [
			starter("uni:round", "shape"),
			starter("uni:eyes_dot", "eyes"),
			starter("uni:mouth_smile", "mouth"),
			{ ...starter("uni:eyes_wide", "eyes"), starter: undefined, price: 100 }
		],
		curation: { hero: ["uni:eyes_wide"], rows: [] }
	};
}

describe("parseCatalogue curation rules", () => {
	it("rejects a sale price at or above the item price, naming the item", () => {
		const catalogue = validCatalogue();
		const items = catalogue.items as Record<string, unknown>[];
		items[3].sale = { price: 100, from: "2026-06-10T00:00:00Z", until: "2026-06-20T00:00:00Z" };
		expect(() => parseCatalogue(catalogue)).toThrow(/uni:eyes_wide/);
	});

	it("rejects an added value that is not a date", () => {
		const catalogue = validCatalogue();
		(catalogue.items as Record<string, unknown>[])[3].added = "yesterday";
		expect(() => parseCatalogue(catalogue)).toThrow();
	});

	it("rejects a hero id that is not an item", () => {
		const catalogue = validCatalogue();
		catalogue.curation = { hero: ["uni:missing"], rows: [] };
		expect(() => parseCatalogue(catalogue)).toThrow(/uni:missing/);
	});

	it("rejects a row item id that is not an item", () => {
		const catalogue = validCatalogue();
		catalogue.curation = {
			hero: [],
			rows: [{ title: "Row", itemIds: ["uni:eyes_wide", "uni:missing"] }]
		};
		expect(() => parseCatalogue(catalogue)).toThrow(/uni:missing/);
	});

	it("accepts a row whose ids all exist", () => {
		const catalogue = validCatalogue();
		catalogue.curation = { hero: [], rows: [{ title: "Row", itemIds: ["uni:eyes_wide"] }] };
		expect(parseCatalogue(catalogue).curation.rows).toHaveLength(1);
	});
});

describe("bundled catalogue curation", () => {
	it("has a non-empty hero list whose ids all exist", () => {
		const catalogue = getCatalogue();
		const ids = new Set(catalogue.items.map((item) => item.id));
		expect(catalogue.curation.hero.length).toBeGreaterThan(0);
		expect(catalogue.curation.hero.filter((id) => !ids.has(id))).toEqual([]);
	});
});
