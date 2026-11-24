// The Shop home: the hero row, the type tiles, then one shelf row per spec in
// order, each with one tabbable card and arrow-key focus along the row.

import { afterEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen, within } from "@testing-library/svelte";
import type { CatalogueItem, Palette } from "$lib/avatar/types";
import type { RuleSetItem } from "$lib/shop/rules";
import type { HeroEntry, HomeRowSpec, ShelfRowSpec } from "$lib/shop/shopRows";

vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({ url: null, set: vi.fn(), destroy: vi.fn() })
}));

import ProbeCards from "./ProbeCards.svelte";

afterEach(cleanup);

function makeItem(id: string): CatalogueItem {
	return {
		id: `uni:${id}`,
		slot: "eyes",
		name: id,
		asset: { kind: "strip", path: "x.png" },
		regions: 0,
		rarity: "common",
		price: 100
	};
}

function makeRow(id: string, itemIds: string[]): ShelfRowSpec {
	return {
		id,
		title: { kind: "literal", text: `Row ${id}` },
		items: itemIds.map(makeItem)
	};
}

const PARTY_RULES: RuleSetItem = {
	id: "uni:rules_party",
	name: "Party Rules",
	mods: ["progressive", "draw_stacking"],
	requires_mods: [],
	rarity: "rare",
	price: 250,
	starter: false,
	hidden: false,
	unlisted: false,
	order: 10
};

const RULES_ROW: HomeRowSpec = {
	id: "rules",
	title: { kind: "message", key: "shop_row_rules", fallback: "Rule sets" },
	items: [PARTY_RULES],
	type: "rules"
};

function itemHero(id: string): HeroEntry {
	return { kind: "item", item: makeItem(id) };
}

const ROWS = [makeRow("new", ["a", "b", "c"]), makeRow("popular", ["d"])];

function renderHome(props: Record<string, unknown> = {}) {
	return render(ProbeCards, {
		props: {
			view: "home",
			rows: ROWS,
			heroEntries: [itemHero("hero")],
			types: ["avatar", "cards"],
			...props
		}
	});
}

const NEON: Palette = {
	id: "uni:neon",
	name: "Neon",
	price: 900,
	swatches: [{ id: "uni:neon:hot", hex: "#ff2d95" }]
};

function rowIds(container: HTMLElement): string[] {
	return [...container.querySelectorAll<HTMLElement>("[data-row-id]")].map(
		(row) => row.dataset.rowId ?? ""
	);
}

function rowCards(container: HTMLElement, rowId: string): HTMLElement[] {
	return [...container.querySelectorAll<HTMLElement>(`[data-row-id="${rowId}"] [data-item-id]`)];
}

describe("ShopHome", () => {
	it("renders the hero, then the type tiles, then each row in order", () => {
		const { container } = renderHome();

		const hero = container.querySelector("[data-hero-id]");
		const tiles = container.querySelector(".type-tiles");
		const rows = [...container.querySelectorAll<HTMLElement>("[data-row-id]")];
		expect(hero).toBeTruthy();
		expect(tiles).toBeTruthy();
		expect(rows.map((row) => row.dataset.rowId)).toEqual(["new", "popular"]);
		expect(hero!.compareDocumentPosition(tiles!) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
		expect(tiles!.compareDocumentPosition(rows[0]) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
		expect(rowCards(container, "new").map((card) => card.dataset.itemId)).toEqual([
			"uni:a",
			"uni:b",
			"uni:c"
		]);
	});

	it("omits the hero row when there are no hero items", () => {
		const { container } = renderHome({ heroEntries: [] });

		expect(container.querySelector("[data-hero-id]")).toBeNull();
		expect(container.querySelector(".hero-row")).toBeNull();
		expect(container.querySelector(".type-tiles")).toBeTruthy();
	});

	it("draws one tile per type and reports the picked type", async () => {
		const ontype = vi.fn();
		const { container } = renderHome({ ontype });

		const tiles = [...container.querySelectorAll<HTMLElement>(".type-tile")];
		expect(tiles.map((tile) => tile.dataset.type)).toEqual(["avatar", "cards"]);
		await fireEvent.click(tiles[1]);

		expect(ontype).toHaveBeenCalledWith("cards");
	});

	it("draws a Background tile and reports it when picked", async () => {
		const ontype = vi.fn();
		const { container } = renderHome({ ontype, types: ["avatar", "cards", "board", "background"] });

		const tile = container.querySelector<HTMLElement>('.type-tile[data-type="background"]');
		expect(tile).toHaveTextContent("Background");
		await fireEvent.click(tile!);

		expect(ontype).toHaveBeenCalledWith("background");
	});

	it("reports the hero item and the row behind See all", async () => {
		const onhero = vi.fn();
		const onseeall = vi.fn();
		const { container } = renderHome({ onhero, onseeall });

		await fireEvent.click(container.querySelector("[data-hero-id] button")!);
		expect(onhero).toHaveBeenCalledWith({ kind: "item", item: makeItem("hero") });

		const popular = container.querySelector<HTMLElement>('[data-row-id="popular"]')!;
		const seeAll = popular.querySelector<HTMLElement>(".shelf-see-all")!;
		expect(seeAll).toHaveClass("pixel-bordered");
		expect(seeAll).not.toHaveClass("pixel-corners");
		await fireEvent.click(seeAll);
		expect(onseeall).toHaveBeenCalledWith(expect.objectContaining({ id: "popular" }));
	});

	it("gives every row exactly one tabbable card, the first", () => {
		const { container } = renderHome();

		expect(rowCards(container, "new").map((card) => card.tabIndex)).toEqual([0, -1, -1]);
		expect(rowCards(container, "popular").map((card) => card.tabIndex)).toEqual([0]);
	});

	it("moves focus along one row with the arrow keys without touching others", async () => {
		const { container } = renderHome();
		const cards = rowCards(container, "new");
		cards[0].focus();

		await fireEvent.keyDown(cards[0], { key: "ArrowRight" });

		expect(document.activeElement).toBe(cards[1]);
		expect(rowCards(container, "new").map((card) => card.tabIndex)).toEqual([-1, 0, -1]);
		expect(rowCards(container, "popular").map((card) => card.tabIndex)).toEqual([0]);
	});

	it("renders a Palettes row after the shelf rows when palettes are passed", async () => {
		const onpalettes = vi.fn();
		const { container } = renderHome({ palettes: [NEON], onpalettes });

		expect(rowIds(container)).toEqual(["new", "popular", "palettes"]);
		const palettes = container.querySelector<HTMLElement>('[data-row-id="palettes"]')!;
		expect(within(palettes).getByRole("heading", { name: "Palettes" })).toBeInTheDocument();
		expect(rowCards(container, "palettes").map((card) => card.dataset.itemId)).toEqual([
			"uni:neon"
		]);
		expect(rowCards(container, "palettes")[0].tabIndex).toBe(0);

		await fireEvent.click(palettes.querySelector(".shelf-see-all")!);
		expect(onpalettes).toHaveBeenCalledTimes(1);
	});

	it("hides the Palettes row when no palette is passed", () => {
		const { container } = renderHome({ palettes: [] });

		expect(container.querySelector('[data-row-id="palettes"]')).toBeNull();
	});

	it("renders an empty home without throwing", () => {
		const { container } = renderHome({ rows: [], heroEntries: [] });

		expect(container.querySelector("[data-row-id]")).toBeNull();
		expect(screen.getByRole("group", { name: "Browse by type" })).toBeInTheDocument();
	});

	it("renders the rules row with rule-set cards and reports its picks", async () => {
		const onseeall = vi.fn();
		const onruleset = vi.fn();
		const { container } = renderHome({
			rows: [ROWS[0], ROWS[1], RULES_ROW],
			onseeall,
			onruleset
		});

		expect(rowIds(container)).toEqual(["new", "popular", "rules"]);
		const rules = container.querySelector<HTMLElement>('[data-row-id="rules"]')!;
		expect(within(rules).getByRole("heading", { name: "Rule sets" })).toBeInTheDocument();
		const [card] = rowCards(container, "rules");
		expect(card.dataset.itemId).toBe(PARTY_RULES.id);
		expect(card.closest(".rule-set-card")).toBeTruthy();
		expect(card).toHaveTextContent("Party Rules");
		expect(card.tabIndex).toBe(0);

		await fireEvent.click(card);
		expect(onruleset).toHaveBeenCalledWith(PARTY_RULES);

		await fireEvent.click(rules.querySelector(".shelf-see-all")!);
		expect(onseeall).toHaveBeenCalledWith(expect.objectContaining({ id: "rules", type: "rules" }));
	});

	it("shows a RULESET hero for a rule-set entry and reports it", async () => {
		const onhero = vi.fn();
		const { container } = renderHome({
			heroEntries: [itemHero("hero"), { kind: "rule", item: PARTY_RULES }],
			onhero
		});

		const hero = container.querySelector<HTMLElement>(`[data-hero-id="${PARTY_RULES.id}"]`)!;
		expect(hero).toHaveTextContent("[RULESET]");
		await fireEvent.click(hero.querySelector("button")!);
		expect(onhero).toHaveBeenCalledWith({ kind: "rule", item: PARTY_RULES });
	});

	it("shows no rules row and no RULESET hero without rule sets", () => {
		const { container } = renderHome();

		expect(container.querySelector('[data-row-id="rules"]')).toBeNull();
		expect(container.textContent).not.toContain("RULESET");
	});
});
