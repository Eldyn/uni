import { describe, expect, it } from "vitest";
import {
	buildSectionItems,
	isLockedSecret,
	sectionSlots,
	slotCount
} from "$lib/collection/collectionRows";
import { getCatalogue } from "$lib/avatar/catalogue";
import type { Catalogue, CatalogueItem } from "$lib/avatar/types";

const NOW = Date.parse("2026-10-26T00:00:00Z");
const DAY_MS = 24 * 60 * 60 * 1000;
const NOTHING_OWNED: ReadonlySet<string> = new Set();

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

function makeCatalogue(items: CatalogueItem[]): Catalogue {
	return {
		version: 1,
		shape_sockets: {},
		palettes: [],
		items,
		curation: { hero: [], rows: [] }
	};
}

function ids(items: CatalogueItem[]): string[] {
	return items.map((item) => item.id);
}

function build(
	items: CatalogueItem[],
	options: { owned?: string[]; featuredIds?: string[]; slots?: string[] } = {}
) {
	return buildSectionItems({
		slots: options.slots ?? ["eyes"],
		catalogue: makeCatalogue(items),
		owned: new Set(options.owned ?? []),
		featuredIds: options.featuredIds ?? [],
		nowMs: NOW
	});
}

describe("sectionSlots", () => {
	it("lists the avatar slots in wardrobe order", () => {
		expect(sectionSlots("avatar")).toEqual([
			"shape",
			"eyes",
			"mouth",
			"head_top",
			"mask",
			"bodywear",
			"set",
			"motif"
		]);
	});

	it("maps cards and board and leaves other sections empty", () => {
		expect(sectionSlots("cards")).toEqual(["card_face", "card_back"]);
		expect(sectionSlots("board")).toEqual(["playmat"]);
		expect(sectionSlots("rules")).toEqual([]);
		expect(sectionSlots("background")).toEqual(["background"]);
		expect(sectionSlots("palettes")).toEqual([]);
		expect(sectionSlots("fx")).toEqual([]);
	});
});

describe("buildSectionItems candidates", () => {
	it("counts starter items as owned", () => {
		const starter = makeItem("starter", { starter: true });
		const bought = makeItem("bought");
		const other = makeItem("other");
		const result = build([starter, bought, other], { owned: [bought.id] });
		expect(ids(result.owned)).toEqual([starter.id, bought.id]);
	});

	it("keeps only items of the requested slots", () => {
		const eyes = makeItem("eyes");
		const mouth = makeItem("mouth", { slot: "mouth" });
		expect(ids(build([eyes, mouth]).all)).toEqual([eyes.id]);
	});

	it("drops hidden items unless owned", () => {
		const hidden = makeItem("hidden", { hidden: true });
		expect(build([hidden]).all).toEqual([]);
		expect(ids(build([hidden], { owned: [hidden.id] }).all)).toEqual([hidden.id]);
	});

	it("never lists unlisted items", () => {
		const unlisted = makeItem("unlisted", { unlisted: true });
		expect(build([unlisted], { owned: [unlisted.id] }).all).toEqual([]);
	});

	it("drops expired unowned items but keeps expired owned ones", () => {
		const expired = makeItem("expired", {
			available_until: new Date(NOW - DAY_MS).toISOString()
		});
		expect(build([expired]).all).toEqual([]);
		expect(ids(build([expired], { owned: [expired.id] }).all)).toEqual([expired.id]);
	});
});

describe("buildSectionItems featured", () => {
	it("keeps featured order and skips owned, unknown and non-shop items", () => {
		const first = makeItem("first");
		const second = makeItem("second");
		const owned = makeItem("owned");
		const starter = makeItem("starter", { starter: true });
		const secret = makeItem("secret", { secret: { hint: "?" } });
		const mouth = makeItem("mouth", { slot: "mouth" });
		const result = build([first, second, owned, starter, secret, mouth], {
			owned: [owned.id],
			featuredIds: [second.id, owned.id, starter.id, secret.id, mouth.id, "uni:missing", first.id]
		});
		expect(ids(result.featured)).toEqual([second.id, first.id]);
	});

	it("caps featured at eight", () => {
		const items = Array.from({ length: 10 }, (_, index) => makeItem(`item${index}`));
		const result = build(items, { featuredIds: ids(items) });
		expect(ids(result.featured)).toEqual(ids(items.slice(0, 8)));
	});
});

describe("buildSectionItems all", () => {
	it("sorts by rarity then catalogue order with locked secrets last", () => {
		const epic = makeItem("epic", { rarity: "epic" });
		const commonB = makeItem("commonB");
		const basic = makeItem("basic", { rarity: "basic" });
		const commonA = makeItem("commonA");
		const lockedSecret = makeItem("locked", { rarity: "basic", secret: { hint: "?" } });
		const unlockedSecret = makeItem("unlocked", { rarity: "rare", secret: { hint: "?" } });
		const result = build([epic, commonB, lockedSecret, basic, unlockedSecret, commonA], {
			owned: [unlockedSecret.id]
		});
		expect(ids(result.all)).toEqual([
			basic.id,
			commonB.id,
			commonA.id,
			unlockedSecret.id,
			epic.id,
			lockedSecret.id
		]);
	});
});

describe("slotCount", () => {
	it("returns zero for a slot with no candidates", () => {
		expect(slotCount("eyes", makeCatalogue([]), NOTHING_OWNED, NOW)).toEqual({
			owned: 0,
			total: 0
		});
	});

	it("counts owned and starter items against the total", () => {
		const catalogue = makeCatalogue([
			makeItem("starter", { starter: true }),
			makeItem("bought"),
			makeItem("other")
		]);
		expect(slotCount("eyes", catalogue, new Set(["uni:bought"]), NOW)).toEqual({
			owned: 2,
			total: 3
		});
	});

	it("reads the bundled catalogue", () => {
		const { owned, total } = slotCount("eyes", getCatalogue(), NOTHING_OWNED, NOW);
		expect(total).toBeGreaterThan(0);
		expect(owned).toBeLessThanOrEqual(total);
	});
});

describe("isLockedSecret", () => {
	const secret = makeItem("secret", { secret: { hint: "?" } });

	it("is true for an unowned secret", () => {
		expect(isLockedSecret(secret, NOTHING_OWNED)).toBe(true);
	});

	it("is false for an owned secret", () => {
		expect(isLockedSecret(secret, new Set([secret.id]))).toBe(false);
	});

	it("is false for a plain item", () => {
		expect(isLockedSecret(makeItem("plain"), NOTHING_OWNED)).toBe(false);
	});
});
