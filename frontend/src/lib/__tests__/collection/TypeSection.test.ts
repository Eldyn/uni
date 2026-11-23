// The generic My Collection section for cards, board, background and rules:
// a Featured row, an Owned grid with an empty state that links to the Shop,
// and an All grid. Each row or grid holds one tab stop that the arrow keys
// move.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen, within } from "@testing-library/svelte";
import { flushSync } from "svelte";
import type { Catalogue, CatalogueItem, CosmeticSlot } from "$lib/avatar/types";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import { setRuleCatalogueForTest, type RuleSetItem } from "$lib/shop/rules";
import { fullLoadout } from "$lib/__tests__/avatar/avatarFixture";

const navigation = vi.hoisted(() => ({ goto: vi.fn() }));

vi.mock("$stores/navigation.svelte", () => ({
	storeNavigation: navigation
}));

vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({ url: null, set: vi.fn(), destroy: vi.fn() })
}));

vi.mock("$lib/avatar/artBoundsLoader", () => ({
	loadItemArtBounds: () => Promise.resolve(null)
}));

import TypeSection from "$components/collection/TypeSection.svelte";
import defaultTileSource from "../../components/collection/DefaultTile.svelte?raw";
import typeSectionSource from "../../components/collection/TypeSection.svelte?raw";

const NOW = Date.parse("2026-10-26T12:00:00Z");

function tableItem(id: string, slot: string, overrides: Partial<CatalogueItem> = {}) {
	return {
		id: `uni:${id}`,
		slot,
		name: id,
		asset: { kind: "still", path: `cards/${id}` },
		regions: 0,
		rarity: "common",
		price: 200,
		...overrides
	} as CatalogueItem;
}

const FACE_STARTER = tableItem("face_classic", "card_face", { starter: true, price: 0 });
const FACE_NEON = tableItem("face_neon", "card_face", { rarity: "rare" });
const BACK_STARS = tableItem("back_stars", "card_back");
const BACK_GOLD = tableItem("back_gold", "card_back");
const MAT_FELT = tableItem("mat_felt", "playmat");
const BACKDROP_MIDNIGHT = tableItem("backdrop_midnight", "background", {
	asset: { kind: "still", path: "backdrops/midnight.png" }
});
const BACKDROP_DUSK = tableItem("backdrop_dusk_sky", "background", {
	rarity: "rare",
	asset: { kind: "still", path: "backdrops/dusk_sky.png" }
});
const FX_SPARK = tableItem("fx_spark", "fx_draw");
const EYES = tableItem("eyes_wide", "eyes");

function catalogue(items: CatalogueItem[], hero: string[] = []): Catalogue {
	return {
		version: 1,
		shape_sockets: {},
		palettes: [],
		items,
		curation: { hero, rows: [] }
	};
}

function ruleSet(id: string, overrides: Partial<RuleSetItem> = {}): RuleSetItem {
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
		order: 10,
		...overrides
	};
}

type SectionProps = {
	section?: "cards" | "board" | "background" | "rules";
	owned?: string[];
	equipped?: string[];
	emptySlots?: CosmeticSlot[];
	selectedId?: string | null;
	ontile?: (item: CatalogueItem) => void;
	ondefault?: (slot: CosmeticSlot) => void;
	onruleset?: (item: RuleSetItem) => void;
};

function renderSection(props: SectionProps = {}) {
	return render(TypeSection, {
		props: {
			section: props.section ?? "cards",
			viewer: fullLoadout(),
			owned: new Set(props.owned ?? []),
			equippedIds: new Set(props.equipped ?? []),
			emptySlots: new Set(props.emptySlots ?? []),
			selectedId: props.selectedId ?? null,
			nowMs: NOW,
			ontile: props.ontile ?? vi.fn(),
			ondefault: props.ondefault,
			onruleset: props.onruleset
		}
	});
}

function findBlock(name: string, scope: ParentNode = document): HTMLElement | null {
	const headings = [...scope.querySelectorAll<HTMLElement>("h2, h3")];
	const heading = headings.find((node) => node.textContent?.trim() === name);
	const section = heading?.closest("section");
	return section instanceof HTMLElement ? section : null;
}

function block(name: string, scope: ParentNode = document): HTMLElement {
	const found = findBlock(name, scope);
	if (!found) throw new Error(`no section for heading ${name}`);
	return found;
}

function cardGroup(name: "Card faces" | "Card backs"): HTMLElement {
	const heading = screen.getByRole("heading", { level: 2, name });
	const group = heading.closest<HTMLElement>("[data-group]");
	if (!group) throw new Error(`no card group for heading ${name}`);
	return group;
}

function tileIds(container: HTMLElement): string[] {
	return [...container.querySelectorAll<HTMLElement>("[data-item-id]")].map(
		(tile) => tile.dataset.itemId ?? ""
	);
}

beforeEach(() => {
	navigation.goto.mockClear();
	setCatalogueForTest(
		catalogue([FACE_STARTER, FACE_NEON, BACK_STARS, BACK_GOLD, MAT_FELT, EYES], [BACK_GOLD.id])
	);
	setRuleCatalogueForTest({ official: [], items: [] });
});

afterEach(cleanup);

describe("TypeSection cards", () => {
	it("splits card faces and backs into their own labelled groups", () => {
		renderSection({ owned: [BACK_STARS.id] });
		const faces = cardGroup("Card faces");
		const backs = cardGroup("Card backs");

		expect(within(faces).queryByRole("heading", { name: "Featured" })).toBeNull();
		expect(tileIds(block("Featured", backs))).toEqual([BACK_GOLD.id]);
		expect(tileIds(block("Owned", faces))).toEqual(["default:card_face", FACE_STARTER.id]);
		expect(tileIds(block("Owned", backs))).toEqual(["default:card_back", BACK_STARS.id]);
		expect(tileIds(block("All", faces)).sort()).toEqual([FACE_STARTER.id, FACE_NEON.id].sort());
		expect(tileIds(block("All", backs)).sort()).toEqual([BACK_STARS.id, BACK_GOLD.id].sort());
		expect(document.querySelector(`[data-item-id="${MAT_FELT.id}"]`)).toBeNull();
		expect(document.querySelector(`[data-item-id="${EYES.id}"]`)).toBeNull();
	});

	it("marks the equipped tile and shows owned tiles as owned", () => {
		renderSection({ owned: [BACK_STARS.id], equipped: [BACK_STARS.id] });
		const tile = block("Owned", cardGroup("Card backs")).querySelector<HTMLElement>(
			`[data-item-id="${BACK_STARS.id}"]`
		);
		expect(tile?.dataset.equipped).toBe("true");
		expect(tile?.dataset.state).toBe("owned");
		const locked = block("All", cardGroup("Card faces")).querySelector<HTMLElement>(
			`[data-item-id="${FACE_NEON.id}"]`
		);
		expect(locked?.dataset.state).toBe("locked");
	});

	it("hides the Featured block and an empty subsection", () => {
		setCatalogueForTest(catalogue([FACE_STARTER, FACE_NEON]));
		renderSection();
		expect(screen.queryByRole("heading", { name: "Featured" })).toBeNull();
		expect(screen.queryByRole("heading", { name: "Card backs" })).toBeNull();
		expect(screen.getAllByRole("heading", { name: "Owned" })).toHaveLength(1);
		expect(screen.getAllByRole("heading", { name: "All" })).toHaveLength(1);
		expect(cardGroup("Card faces")).toBeTruthy();
	});

	it("does not show the empty Owned prompt while the Default tiles are owned", () => {
		setCatalogueForTest(catalogue([FACE_NEON, BACK_STARS]));
		renderSection();
		const cases = [
			["Card faces", "default:card_face"],
			["Card backs", "default:card_back"]
		] as const;
		for (const [name, defaultId] of cases) {
			const owned = block("Owned", cardGroup(name));
			expect(tileIds(owned)).toContain(defaultId);
			expect(within(owned).queryByText("Nothing yet.")).toBeNull();
			expect(within(owned).queryByRole("button", { name: /Browse Shop/ })).toBeNull();
		}
		expect(navigation.goto).not.toHaveBeenCalled();
	});

	it("gives every row and grid exactly one tab stop", () => {
		renderSection({ owned: [BACK_STARS.id] });
		for (const name of ["Card faces", "Card backs"] as const) {
			const scope = cardGroup(name);
			for (const blockName of ["Featured", "Owned", "All"]) {
				const found = findBlock(blockName, scope);
				if (found) {
					expect(found.querySelectorAll('[data-item-id][tabindex="0"]')).toHaveLength(1);
				}
			}
		}
	});

	it("moves the tab stop with the arrow keys", async () => {
		renderSection();
		const tiles = [
			...block("All", cardGroup("Card faces")).querySelectorAll<HTMLElement>("[data-item-id]")
		];
		tiles[0].focus();
		await fireEvent.keyDown(tiles[0], { key: "ArrowRight" });
		flushSync();
		expect(document.activeElement).toBe(tiles[1]);
		expect(tiles[1].getAttribute("tabindex")).toBe("0");
		expect(tiles[0].getAttribute("tabindex")).toBe("-1");
		await fireEvent.keyDown(tiles[1], { key: "End" });
		flushSync();
		expect(document.activeElement).toBe(tiles[tiles.length - 1]);
	});

	it("calls ontile with the item when a tile is clicked", async () => {
		const ontile = vi.fn();
		renderSection({ ontile });
		const tile = block("All", cardGroup("Card faces")).querySelector<HTMLElement>(
			`[data-item-id="${FACE_NEON.id}"]`
		);
		if (!tile) throw new Error("missing tile");
		await fireEvent.click(tile);
		expect(ontile).toHaveBeenCalledWith(expect.objectContaining({ id: FACE_NEON.id }));
	});

	it("gives the Featured row the shared accent scrollbar", () => {
		renderSection({ owned: [BACK_STARS.id] });
		const row = block("Featured", cardGroup("Card backs")).querySelector(".collection-row");
		expect(row).toHaveClass("scrollbar-accent");
		expect(typeSectionSource).not.toMatch(/scrollbar-width:\s*thin/);
		expect(typeSectionSource).not.toMatch(/scrollbar-color:/);
	});
});

describe("TypeSection Default tiles", () => {
	function defaultTile(slot: CosmeticSlot): HTMLElement {
		const found = document.querySelector<HTMLElement>(`[data-item-id="default:${slot}"]`);
		if (!found) throw new Error(`no default tile for ${slot}`);
		return found;
	}

	it("puts the Default tiles first in Owned only, never with a price", () => {
		renderSection({ owned: [BACK_STARS.id] });
		const faces = cardGroup("Card faces");
		const backs = cardGroup("Card backs");
		expect(tileIds(block("All", faces))).not.toContain("default:card_face");
		expect(tileIds(block("All", backs))).not.toContain("default:card_back");
		expect(tileIds(block("Featured", backs))).not.toContain("default:card_back");
		const face = defaultTile("card_face");
		expect(face).toHaveTextContent("Default");
		expect(face.getAttribute("aria-label")).toMatch(/default.*card face/i);
		expect(face.querySelector(".tile-price")).toBeNull();
	});

	it("composes the standard face and its border on the Default card face tile", () => {
		renderSection();
		const face = defaultTile("card_face").querySelector(".tile-face .skin-face");
		expect(face?.getAttribute("data-face")).toBe("7");
		expect(face?.innerHTML).toContain("/assets/cards/7.png");
		expect(face?.innerHTML).toContain("/assets/cards/border.png");
		expect(defaultTile("card_face").querySelector("img.default-art")).toBeNull();
		expect(defaultTile("card_back").querySelector("img")?.getAttribute("src")).toContain(
			"/assets/cards/back.png"
		);
	});

	it("marks the Default tile equipped while its slot is empty", () => {
		renderSection({ owned: [BACK_STARS.id], emptySlots: ["card_face"] });
		expect(defaultTile("card_face").dataset.equipped).toBe("true");
		expect(defaultTile("card_face").getAttribute("aria-label")).toMatch(/equipped/i);
		expect(defaultTile("card_face").querySelector(".tile-equipped")).toHaveTextContent("✓");
		expect(defaultTile("card_back").dataset.equipped).toBe("false");
		expect(defaultTileSource).toMatch(
			/\.tile-equipped\s*\{[^}]*width:\s*1\.5rem;[^}]*height:\s*1\.5rem;/s
		);
	});

	it("marks the selected Default tile and reports its slot on click", async () => {
		const ondefault = vi.fn();
		renderSection({ section: "board", ondefault, selectedId: "default:playmat" });
		expect(defaultTile("playmat").dataset.selected).toBe("true");
		await fireEvent.click(defaultTile("playmat"));
		expect(ondefault).toHaveBeenCalledWith("playmat");
	});

	it("keeps one tab stop in each Owned grid with the Default tiles in it", () => {
		renderSection({ owned: [BACK_STARS.id] });
		for (const name of ["Card faces", "Card backs"] as const) {
			expect(
				block("Owned", cardGroup(name)).querySelectorAll('[data-item-id][tabindex="0"]')
			).toHaveLength(1);
		}
	});

	it("draws the background Default as the neutral table backdrop", () => {
		setCatalogueForTest(catalogue([BACKDROP_MIDNIGHT]));
		renderSection({ section: "background" });
		const tile = defaultTile("background");
		expect(tile.querySelector("img")).toBeNull();
		const flat = tile.querySelector<HTMLElement>('.default-flat[data-slot="background"]');
		expect(flat).not.toBeNull();
		expect(defaultTileSource).toMatch(/\.default-flat\s*\{[^}]*background-color:\s*var\(--table\)/);
		expect(defaultTileSource).toMatch(/\.default-flat\s*\{[^}]*inset:\s*0;/);
	});
});

describe("TypeSection board", () => {
	it("shows only playmats", () => {
		renderSection({ section: "board" });
		expect(tileIds(block("All"))).toEqual([MAT_FELT.id]);
	});

	it("shows the coming soon text when the section has no items", () => {
		setCatalogueForTest(catalogue([FACE_NEON]));
		renderSection({ section: "board" });
		expect(screen.getByText("Coming soon")).toBeTruthy();
		expect(document.querySelector("[data-item-id]")).toBeNull();
	});
});

describe("TypeSection background", () => {
	beforeEach(() => {
		setCatalogueForTest(
			catalogue([MAT_FELT, BACKDROP_MIDNIGHT, BACKDROP_DUSK, FX_SPARK], [BACKDROP_DUSK.id])
		);
	});

	it("shows only background items in Featured, Owned and All", () => {
		renderSection({ section: "background", owned: [BACKDROP_MIDNIGHT.id] });
		expect(tileIds(block("Featured"))).toEqual([BACKDROP_DUSK.id]);
		expect(tileIds(block("Owned"))).toEqual(["default:background", BACKDROP_MIDNIGHT.id]);
		expect(tileIds(block("All")).sort()).toEqual([BACKDROP_DUSK.id, BACKDROP_MIDNIGHT.id].sort());
		expect(document.querySelector(`[data-item-id="${MAT_FELT.id}"]`)).toBeNull();
		expect(document.querySelector(`[data-item-id="${FX_SPARK.id}"]`)).toBeNull();
	});

	it("does not show the empty Owned prompt while the Default background is owned", () => {
		renderSection({ section: "background" });
		const owned = block("Owned");
		expect(tileIds(owned)).toEqual(["default:background"]);
		expect(within(owned).queryByText("Nothing yet.")).toBeNull();
		expect(within(owned).queryByRole("button", { name: /Browse Shop/ })).toBeNull();
	});

	it("draws a background tile with its poster art", () => {
		renderSection({ section: "background", owned: [BACKDROP_MIDNIGHT.id] });
		const tile = block("Owned").querySelector<HTMLElement>(
			`[data-item-id="${BACKDROP_MIDNIGHT.id}"]`
		);
		const poster = tile?.querySelector<HTMLImageElement>(".stage-poster");
		expect(poster?.getAttribute("src")).toContain("/assets/backdrops/midnight.png");
	});
});

describe("TypeSection rules", () => {
	const PARTY = ruleSet("rules_party", { order: 20 });
	const CLASSIC = ruleSet("rules_classic", { starter: true, price: 0, order: 10 });
	const HIDDEN = ruleSet("rules_hidden", { hidden: true, order: 30 });
	const UNLISTED = ruleSet("rules_unlisted", { unlisted: true, order: 40 });

	beforeEach(() => {
		setRuleCatalogueForTest({ official: [], items: [PARTY, CLASSIC, HIDDEN, UNLISTED] });
	});

	it("renders rule-set cards in Owned and All without a Featured block", () => {
		renderSection({ section: "rules" });
		expect(screen.queryByRole("heading", { name: "Featured" })).toBeNull();
		expect(tileIds(block("Owned"))).toEqual([CLASSIC.id]);
		expect(tileIds(block("All"))).toEqual([CLASSIC.id, PARTY.id]);
		expect(document.querySelector(".rule-set-card")).not.toBeNull();
		expect(document.querySelector(".collection-tile")).toBeNull();
		expect(document.querySelector('[data-item-id^="default:"]')).toBeNull();
	});

	it("lists an owned hidden rule set", () => {
		renderSection({ section: "rules", owned: [HIDDEN.id] });
		expect(tileIds(block("Owned"))).toEqual([CLASSIC.id, HIDDEN.id]);
	});

	it("shows the empty Owned prompt only when the grid is truly empty", async () => {
		setRuleCatalogueForTest({ official: [], items: [PARTY] });
		renderSection({ section: "rules" });
		const owned = block("Owned");
		expect(tileIds(owned)).toEqual([]);
		expect(within(owned).getByText("Nothing yet.")).toBeTruthy();
		const prompt = owned.querySelector<HTMLElement>(".owned-empty")!;
		const browse = within(owned).getByRole("button", { name: /Browse Shop/ });
		expect(prompt).toHaveClass("pixel-bordered");
		expect(prompt).not.toHaveClass("pixel-corners");
		expect(browse).toHaveClass("pixel-bordered");
		expect(browse).not.toHaveClass("pixel-corners");
		const css = typeSectionSource.slice(typeSectionSource.indexOf("<style>"));
		expect(css).toMatch(/\.owned-empty\s*\{[^}]*--pc-fill:\s*var\(--surface-deep\)/);
		expect(css).toMatch(/\.browse-shop\s*\{[^}]*--pc-border:\s*var\(--accent\)/);
		expect(css).not.toMatch(/\.browse-shop\s*\{[^}]*border:\s*2px solid/);
		await fireEvent.click(browse);
		expect(navigation.goto).toHaveBeenCalledWith("shop");
	});

	it("gives each rule grid one tab stop and calls onruleset on click", async () => {
		const onruleset = vi.fn();
		renderSection({ section: "rules", onruleset });
		for (const name of ["Owned", "All"]) {
			expect(block(name).querySelectorAll('[data-item-id][tabindex="0"]')).toHaveLength(1);
		}
		const card = block("All").querySelector<HTMLElement>(`[data-item-id="${PARTY.id}"]`);
		if (!card) throw new Error("missing rule card");
		await fireEvent.click(card);
		expect(onruleset).toHaveBeenCalledWith(expect.objectContaining({ id: PARTY.id }));
	});
});
