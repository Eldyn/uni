// The Shop screen: the Home feed (hero row, type tiles, shelf rows), the feed
// and type grids, the detail panels, the purchase flow, the keyboard focus and
// the backdrop. The economy and avatar stores are mocked so the screen runs
// without a server or a real bake.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen, within } from "@testing-library/svelte";
import { flushSync, tick } from "svelte";
import MockThrelte from "$lib/__tests__/components/MockThrelte.svelte";
import ShopScreen from "$components/shop/ShopScreen.svelte";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import { setRuleCatalogueForTest } from "$lib/shop/rules";
import { setShopBackend, storeShop } from "$lib/stores/shop.svelte";
import { storeAuth } from "$stores/auth.svelte";
import { storeAvatar } from "$stores/avatar.svelte";
import { storeCosmetics } from "$stores/cosmetics.svelte";
import { storeI18n } from "$stores/i18n.svelte";
import { storeNavigation } from "$stores/navigation.svelte";
import { storeNavContext } from "$stores/navContext.svelte";
import { storeBlanks } from "$stores/blanks.svelte";
import { storeShopSpace } from "$stores/shopSpace.svelte";
import type { BuyResult, PopularItem } from "$lib/shop/shopBackend";
import type { Catalogue, CatalogueItem } from "$lib/avatar/types";
import type { RuleSetItem } from "$lib/shop/rules";
import { avatarFixture } from "$lib/__tests__/avatar/avatarFixture";
import shopSource from "../../components/shop/ShopScreen.svelte?raw";
import ruleSetSource from "../../components/shop/RuleSetCard.svelte?raw";

const STARTERS = ["uni:round", "uni:eyes_dot", "uni:mouth_smile"];

const ALL_IDS = [
	"uni:round",
	"uni:eyes_dot",
	"uni:eyes_wide",
	"uni:mouth_smile",
	"uni:hat_cap",
	"uni:hat_float",
	"uni:mask_bandit",
	"uni:body_scarf",
	"uni:set_suit",
	"uni:motif_patches"
];

/** The buyable fixture items in catalogue order; the starters are never listed. */
const FOR_SALE_IDS = ALL_IDS.filter((id) => !STARTERS.includes(id));

/** The Avatar type grid order: lowest rarity first, then by name. */
const AVATAR_TYPE_IDS = [
	"uni:hat_cap",
	"uni:hat_float",
	"uni:eyes_wide",
	"uni:mask_bandit",
	"uni:body_scarf",
	"uni:motif_patches",
	"uni:set_suit"
];

const DAY_MS = 24 * 60 * 60 * 1000;

function isoFromNow(days: number): string {
	return new Date(Date.now() + days * DAY_MS).toISOString();
}

const RULE_ITEM: RuleSetItem = {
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

const { shopMock } = vi.hoisted(() => ({
	shopMock: {
		balance: 1500,
		owned: new Set(["uni:round", "uni:eyes_dot", "uni:mouth_smile"]),
		buy: vi.fn(),
		fetchMine: vi.fn(),
		wishlist: vi.fn(),
		toggleWishlist: vi.fn(),
		popular: vi.fn(),
		needsLogin: false
	}
}));

const { bakedSets } = vi.hoisted(() => ({ bakedSets: [] as unknown[] }));

vi.mock("@threlte/core", () => ({
	Canvas: MockThrelte,
	T: new Proxy(
		{},
		{
			get: () => MockThrelte
		}
	),
	useThrelte: () => ({ invalidate: vi.fn() })
}));

vi.mock("$stores/navigation.svelte", () => ({
	storeNavigation: { gotoAuth: vi.fn(), back: vi.fn() }
}));

vi.mock("$stores/auth.svelte", () => ({
	storeAuth: { isGuest: false, isLoggedIn: true }
}));

vi.mock("$stores/avatar.svelte", () => ({
	storeAvatar: { loadout: null, fetchMine: vi.fn() }
}));

vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({
		url: null,
		set: (loadout: unknown) => bakedSets.push(loadout),
		destroy: vi.fn()
	})
}));

function fixture(overrides: Partial<Catalogue> = {}): Catalogue {
	return { ...avatarFixture(), curation: { hero: ALL_IDS, rows: [] }, ...overrides };
}

/** The fixture with per-item overrides merged in by id. */
function fixtureWith(
	patches: Record<string, Partial<CatalogueItem>>,
	overrides: Partial<Catalogue> = {}
): Catalogue {
	const base = fixture(overrides);
	return {
		...base,
		items: base.items.map((item) => ({ ...item, ...patches[item.id] }))
	};
}

const BACKDROP_MIDNIGHT: CatalogueItem = {
	id: "uni:backdrop_midnight",
	slot: "background",
	name: "Midnight",
	asset: { kind: "still", path: "backdrops/midnight.png", bob: [[0, 0]] },
	regions: 0,
	tint: "none",
	rarity: "common",
	price: 300
};

/** A table cosmetic: the Game and Art modes are its picker. */
const CARD_FACE: CatalogueItem = {
	id: "uni:card_face_neon",
	slot: "card_face",
	name: "Neon",
	asset: { kind: "still", path: "cards/skins/neon", bob: [[0, 0]] },
	regions: 0,
	tint: "none",
	rarity: "rare",
	price: 300
};

const BACKDROP_DUSK_SKY: CatalogueItem = {
	...BACKDROP_MIDNIGHT,
	id: "uni:backdrop_dusk_sky",
	name: "Dusk Sky",
	asset: { kind: "still", path: "backdrops/dusk_sky.png", bob: [[0, 0]] },
	rarity: "rare",
	price: 500
};

/** The fixture plus both background items. */
function fixtureWithBackdrops(): Catalogue {
	const base = fixture();
	return { ...base, items: [...base.items, BACKDROP_MIDNIGHT, BACKDROP_DUSK_SKY] };
}

function cardIds(container: HTMLElement): string[] {
	return [...container.querySelectorAll<HTMLElement>("[data-item-id]")].map(
		(card) => card.dataset.itemId ?? ""
	);
}

/** The first card for the item, wherever it shows. */
function cardFor(container: HTMLElement, id: string): HTMLElement {
	const card = container.querySelector<HTMLElement>(`[data-item-id="${id}"]`);
	if (!card) throw new Error(`no card for ${id}`);
	return card;
}

function rowIds(container: HTMLElement): string[] {
	return [...container.querySelectorAll<HTMLElement>("[data-row-id]")].map(
		(row) => row.dataset.rowId ?? ""
	);
}

function row(container: HTMLElement, id: string): HTMLElement {
	const found = container.querySelector<HTMLElement>(`[data-row-id="${id}"]`);
	if (!found) throw new Error(`no row ${id}`);
	return found;
}

function typeTile(container: HTMLElement, type: string): HTMLElement {
	const tile = container.querySelector<HTMLElement>(`.type-tile[data-type="${type}"]`);
	if (!tile) throw new Error(`no ${type} tile`);
	return tile;
}

/** Every item id shown anywhere: hero tiles and cards. */
function shownIds(container: HTMLElement): string[] {
	const heroes = [...container.querySelectorAll<HTMLElement>("[data-hero-id]")].map(
		(hero) => hero.dataset.heroId ?? ""
	);
	return [...heroes, ...cardIds(container)];
}

function itemView(container: HTMLElement): HTMLElement {
	const view = container.querySelector<HTMLElement>(".item-view");
	if (!view) throw new Error("no item view");
	return view;
}

/** The item view's buy / use / owned button. */
function itemAction(container: HTMLElement): HTMLButtonElement {
	const action = itemView(container).querySelector<HTMLButtonElement>(".item-action");
	if (!action) throw new Error("no item action");
	return action;
}

/** Opens the item view from a card, then the purchase modal from its Buy. */
async function openPurchase(container: HTMLElement, id: string): Promise<HTMLElement> {
	await fireEvent.click(cardFor(container, id));
	await fireEvent.click(itemAction(container));
	return screen.getByRole("dialog");
}

async function closeItemView(container: HTMLElement): Promise<void> {
	await fireEvent.click(within(itemView(container)).getByRole("button", { name: "Back to shop" }));
}

function paletteView(container: HTMLElement): HTMLElement {
	const view = container.querySelector<HTMLElement>(".palette-view");
	if (!view) throw new Error("no palette view");
	return view;
}

function paletteAction(container: HTMLElement): HTMLButtonElement {
	const action = paletteView(container).querySelector<HTMLButtonElement>(".item-action");
	if (!action) throw new Error("no palette action");
	return action;
}

/** Opens the Neon palette view from the Home row, then its purchase modal. */
async function openPalettePurchase(container: HTMLElement): Promise<HTMLElement> {
	await fireEvent.click(row(container, "palettes").querySelector(".palette-card")!);
	await fireEvent.click(paletteAction(container));
	return screen.getByRole("dialog");
}

/** True while the Home or grid content is on screen. */
function feedShown(container: HTMLElement): boolean {
	return container.querySelector("[data-hero-id], [data-row-id], .type-tile, .feed-title") !== null;
}

/** Picks a feed the way the shell's nav does. */
function setFeed(feed: typeof storeShopSpace.feed): void {
	storeNavContext.current?.onSelect(feed);
	flushSync();
}

beforeEach(async () => {
	vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockReturnValue(null);
	setCatalogueForTest(fixture());
	setRuleCatalogueForTest({ official: [], items: [] });
	setShopBackend(shopMock);
	shopMock.balance = 1500;
	shopMock.owned = new Set(STARTERS);
	shopMock.buy.mockReset();
	shopMock.fetchMine.mockReset();
	shopMock.wishlist.mockReset();
	shopMock.wishlist.mockResolvedValue({ ok: true, items: [] });
	shopMock.toggleWishlist.mockReset();
	shopMock.toggleWishlist.mockImplementation(async (itemId: string) => ({
		ok: true,
		items: [itemId]
	}));
	shopMock.popular.mockReset();
	shopMock.popular.mockResolvedValue({ ok: true, items: [] });
	shopMock.needsLogin = false;
	storeAuth.isGuest = false;
	storeAuth.isLoggedIn = true;
	storeAvatar.loadout = null;
	storeNavigation.gotoAuth.mockReset();
	storeShopSpace.feed = "home";
	bakedSets.length = 0;
	// INFO: the wishlist and popular shelves live in the store module, so clear
	// the previous test's state before the screen mounts.
	await storeShop.fetchWishlist();
	await storeShop.fetchPopular(7);
});

afterEach(() => {
	cleanup();
	vi.restoreAllMocks();
});

describe("ShopScreen", () => {
	it("has no screen title; the top bar shows it", () => {
		render(ShopScreen);
		flushSync();

		expect(screen.queryByRole("heading", { level: 1 })).not.toBeInTheDocument();
	});

	it("has no balance chip; the top bar carries it", () => {
		const { container } = render(ShopScreen);
		flushSync();

		expect(container.querySelector("[data-balance]")).toBeNull();
	});

	it("keeps the exact pinned root and leaves the backdrop to the shell", () => {
		const { container } = render(ShopScreen);
		flushSync();

		const root = container.querySelector(".shop-screen");
		expect(root).toBeTruthy();
		expect(root?.getAttribute("style") ?? "").toContain("background-color");
		expect(container.querySelectorAll(".shop-backdrop")).toHaveLength(0);
	});

	it("renders no old sidebar, section chips or category tiles", () => {
		const { container } = render(ShopScreen);
		flushSync();

		expect(container.querySelector(".shop-sidebar")).toBeNull();
		expect(screen.queryByRole("tablist")).toBeNull();
		expect(container.querySelector(".category-tile")).toBeNull();
		expect(shopSource).not.toMatch(/ShopSidebar|SlotTabs|CategoryTile|SECTION_DEFS/);
	});

	it("shows the hero row, the type tiles and a NEW row on the Home feed", () => {
		setCatalogueForTest(fixtureWith({ "uni:hat_cap": { added: isoFromNow(-2) } }));
		const { container } = render(ShopScreen);
		flushSync();

		expect(container.querySelectorAll("[data-hero-id]").length).toBeGreaterThan(0);
		expect(
			[...container.querySelectorAll<HTMLElement>(".type-tile")].map((tile) => tile.dataset.type)
		).toEqual(["avatar", "cards", "board"]);
		expect(rowIds(container)[0]).toBe("new");
		expect(within(row(container, "new")).getByRole("heading", { name: "New" })).toBeTruthy();
		expect(row(container, "new").querySelector('[data-item-id="uni:hat_cap"]')).toBeTruthy();
		expect(container.querySelector('[data-filter="rarity"]')).toBeNull();
	});

	it("leads the hero row with one large tile and fills the rest small", () => {
		const { container } = render(ShopScreen);
		flushSync();

		expect(container.querySelectorAll('.shop-hero[data-size="large"]')).toHaveLength(1);
		expect(container.querySelectorAll('.shop-hero[data-size="small"]')).toHaveLength(4);
	});

	it("gives every shelf row exactly one tabbable card", () => {
		const { container } = render(ShopScreen);
		flushSync();

		const rows = [...container.querySelectorAll<HTMLElement>("[data-row-id]")];
		expect(rows.length).toBeGreaterThan(0);
		for (const shelf of rows) {
			const tabbable = [...shelf.querySelectorAll<HTMLElement>("[data-item-id]")].filter(
				(card) => card.tabIndex === 0
			);
			expect(tabbable).toHaveLength(1);
		}
	});

	it("moves along a shelf row with the arrow keys", async () => {
		const { container } = render(ShopScreen);
		flushSync();

		const cards = [
			...row(container, "type-avatar").querySelectorAll<HTMLElement>("[data-item-id]")
		];
		cards[0].focus();
		await fireEvent.keyDown(cards[0], { key: "ArrowRight" });

		expect(document.activeElement).toBe(cards[1]);
		expect(cards[1].tabIndex).toBe(0);
		expect(cards[0].tabIndex).toBe(-1);
	});

	it("passes the screen clock to the cards for the NEW flag", () => {
		setCatalogueForTest(
			fixtureWith({
				"uni:hat_cap": { added: isoFromNow(-2) },
				"uni:hat_float": { added: isoFromNow(-60) }
			})
		);
		const { container } = render(ShopScreen);
		flushSync();

		expect(cardFor(container, "uni:hat_cap").querySelector(".new-flag")).toBeTruthy();
		expect(cardFor(container, "uni:hat_float").querySelector(".new-flag")).toBeNull();
	});

	it("lists only items with an active sale on the Sale feed", () => {
		setCatalogueForTest(
			fixtureWith({
				"uni:hat_cap": { sale: { price: 40, from: isoFromNow(-1), until: isoFromNow(1) } },
				"uni:hat_float": { sale: { price: 40, from: isoFromNow(-3), until: isoFromNow(-1) } },
				"uni:mask_bandit": { sale: { price: 90, from: isoFromNow(1), until: isoFromNow(3) } }
			})
		);
		const { container } = render(ShopScreen);
		flushSync();

		setFeed("sale");

		expect(screen.getByRole("heading", { level: 2, name: "Sale" })).toBeInTheDocument();
		expect(cardIds(container)).toEqual(["uni:hat_cap"]);
		expect(cardFor(container, "uni:hat_cap").querySelector(".sale-flag")).toHaveTextContent("-50%");
	});

	it("hides expired and future sales from every row and card", () => {
		setCatalogueForTest(
			fixtureWith({
				"uni:hat_float": { sale: { price: 40, from: isoFromNow(-3), until: isoFromNow(-1) } },
				"uni:mask_bandit": { sale: { price: 90, from: isoFromNow(1), until: isoFromNow(3) } }
			})
		);
		const { container } = render(ShopScreen);
		flushSync();

		expect(rowIds(container)).not.toContain("sale");
		expect(container.querySelector(".sale-flag")).toBeNull();
		expect(container.querySelector(".price-old")).toBeNull();
	});

	it("orders the Cheapest feed by the price paid now", () => {
		setCatalogueForTest(
			fixtureWith({
				"uni:set_suit": { sale: { price: 10, from: isoFromNow(-1), until: isoFromNow(1) } }
			})
		);
		const { container } = render(ShopScreen);
		flushSync();

		setFeed("cheapest");

		expect(cardIds(container)).toEqual([
			"uni:set_suit",
			"uni:eyes_wide",
			"uni:hat_cap",
			"uni:hat_float",
			"uni:mask_bandit",
			"uni:body_scarf",
			"uni:motif_patches"
		]);
	});

	it("orders the Popular feed by rank, the rest in catalogue order", async () => {
		const popular: PopularItem[] = [
			{ item: "uni:motif_patches", purchases: 4, wishlists: 2 },
			{ item: "uni:hat_cap", purchases: 2, wishlists: 12 }
		];
		shopMock.popular.mockResolvedValue({ ok: true, items: popular });
		const { container } = render(ShopScreen);
		flushSync();

		await vi.waitFor(() => expect(storeShop.popular).toHaveLength(2));
		expect(rowIds(container)).toContain("popular");
		setFeed("popular");

		expect(cardIds(container)).toEqual([
			"uni:motif_patches",
			"uni:hat_cap",
			"uni:eyes_wide",
			"uni:hat_float",
			"uni:mask_bandit",
			"uni:body_scarf",
			"uni:set_suit"
		]);
	});

	it("uses the catalogue order on the Popular feed when nothing is ranked", () => {
		const { container } = render(ShopScreen);
		flushSync();

		setFeed("popular");

		expect(rowIds(container)).toEqual([]);
		expect(cardIds(container)).toEqual(FOR_SALE_IDS);
	});

	it("lists recently added items, newest first, on the New feed", () => {
		setCatalogueForTest(
			fixtureWith({
				"uni:hat_cap": { added: isoFromNow(-5) },
				"uni:set_suit": { added: isoFromNow(-1) },
				"uni:hat_float": { added: isoFromNow(-45) }
			})
		);
		const { container } = render(ShopScreen);
		flushSync();

		setFeed("new");

		expect(cardIds(container)).toEqual(["uni:set_suit", "uni:hat_cap"]);
	});

	it("shows the empty-state line on an empty Wishlist feed", () => {
		const { container } = render(ShopScreen);
		flushSync();

		setFeed("wishlist");

		expect(cardIds(container)).toEqual([]);
		expect(screen.getByText(/nothing here/i)).toBeInTheDocument();
	});

	it("lists only the wanted items on the Wishlist feed", async () => {
		shopMock.wishlist.mockResolvedValue({ ok: true, items: ["uni:hat_cap"] });
		const { container } = render(ShopScreen);
		flushSync();

		await vi.waitFor(() => expect(storeShop.wishlist.has("uni:hat_cap")).toBe(true));
		setFeed("wishlist");

		expect(cardIds(container)).toEqual(["uni:hat_cap"]);
	});

	it("opens a type grid from its tile and drops it when the feed changes", async () => {
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(typeTile(container, "avatar"));

		expect(screen.getByRole("heading", { level: 2, name: "Avatar" })).toBeInTheDocument();
		expect(cardIds(container)).toEqual([...AVATAR_TYPE_IDS, "uni:neon"]);
		expect(container.querySelector("[data-hero-id]")).toBeNull();
		expect(container.querySelector(".type-plate")).toBeNull();

		setFeed("cheapest");

		expect(screen.getByRole("heading", { level: 2, name: "Cheapest" })).toBeInTheDocument();
		expect(cardIds(container)).not.toContain("uni:neon");
	});

	it("returns from a type grid to Home when the Home feed is picked again", async () => {
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(typeTile(container, "board"));
		expect(screen.getByText(/nothing here/i)).toBeInTheDocument();

		storeNavContext.current?.onSelect("home");
		flushSync();

		expect(container.querySelector("[data-hero-id]")).toBeTruthy();
		expect(screen.queryByText(/nothing here/i)).toBeNull();
	});

	it("opens the row's feed from See all", async () => {
		setCatalogueForTest(fixtureWith({ "uni:hat_cap": { added: isoFromNow(-2) } }));
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(row(container, "new").querySelector(".shelf-see-all")!);

		expect(storeShopSpace.feed).toBe("new");
		expect(cardIds(container)).toEqual(["uni:hat_cap"]);
	});

	it("opens the row's type grid from See all", async () => {
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(row(container, "type-avatar").querySelector(".shelf-see-all")!);

		expect(storeShopSpace.feed).toBe("home");
		expect(cardIds(container)).toEqual([...AVATAR_TYPE_IDS, "uni:neon"]);
	});

	it("opens a themed row's full list from See all", async () => {
		setCatalogueForTest(
			fixture({
				curation: {
					hero: [],
					rows: [{ title: "Hat week", itemIds: ["uni:hat_float", "uni:hat_cap", "uni:gone"] }]
				}
			})
		);
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(row(container, "theme-0").querySelector(".shelf-see-all")!);

		expect(screen.getByRole("heading", { level: 2, name: "Hat week" })).toBeInTheDocument();
		expect(cardIds(container)).toEqual(["uni:hat_float", "uni:hat_cap"]);
	});

	it("keeps an item whose window has closed out of every row unless owned", () => {
		setCatalogueForTest(
			fixtureWith({
				"uni:hat_cap": { available_until: isoFromNow(-1) },
				"uni:hat_float": { available_until: isoFromNow(-1) }
			})
		);
		shopMock.owned = new Set([...STARTERS, "uni:hat_float"]);
		const { container } = render(ShopScreen);
		flushSync();

		expect(shownIds(container)).not.toContain("uni:hat_cap");
		expect(shownIds(container)).toContain("uni:hat_float");

		setFeed("cheapest");
		expect(cardIds(container)).not.toContain("uni:hat_cap");
	});

	it("never shows starter, hidden, unlisted or secret items", () => {
		const base = fixtureWith({
			"uni:hat_cap": { hidden: true },
			"uni:hat_float": { unlisted: true }
		});
		const secret = {
			...base.items.find((item) => item.id === "uni:mask_bandit")!,
			secret: { hint: "a masked stranger" }
		} as CatalogueItem;
		setCatalogueForTest({
			...base,
			items: base.items.map((item) => (item.id === secret.id ? secret : item))
		});
		shopMock.owned = new Set([...STARTERS, "uni:hat_cap", "uni:mask_bandit"]);
		const { container } = render(ShopScreen);
		flushSync();

		for (const id of [...STARTERS, "uni:hat_cap", "uni:hat_float", "uni:mask_bandit"]) {
			expect(shownIds(container)).not.toContain(id);
		}
		setFeed("cheapest");
		expect(cardIds(container)).toEqual([
			"uni:eyes_wide",
			"uni:body_scarf",
			"uni:motif_patches",
			"uni:set_suit"
		]);
	});

	it("keeps the feed and retitles it when the locale changes", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		setFeed("sale");

		try {
			await storeI18n.setLocale("it");
			flushSync();

			expect(storeShopSpace.feed).toBe("sale");
			expect(screen.getByRole("heading", { level: 2, name: "Saldi" })).toBeInTheDocument();
			expect(container.querySelector("[data-hero-id]")).toBeNull();
		} finally {
			await storeI18n.setLocale("en");
		}
	});

	it("shows a Background tile and row once a background item is for sale", () => {
		const { container } = render(ShopScreen);
		flushSync();
		expect(container.querySelector('.type-tile[data-type="background"]')).toBeNull();
		expect(rowIds(container)).not.toContain("type-background");
		cleanup();

		setCatalogueForTest(fixtureWithBackdrops());
		const second = render(ShopScreen);
		flushSync();

		expect(typeTile(second.container, "background")).toHaveTextContent("Background");
		const backgroundRow = row(second.container, "type-background");
		expect(cardIds(backgroundRow).sort()).toEqual(
			[BACKDROP_DUSK_SKY.id, BACKDROP_MIDNIGHT.id].sort()
		);
		expect(cardIds(row(second.container, "type-avatar"))).not.toContain(BACKDROP_MIDNIGHT.id);
	});

	it("opens the Background grid from its tile with both items", async () => {
		setCatalogueForTest(fixtureWithBackdrops());
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(typeTile(container, "background"));

		expect(screen.getByRole("heading", { level: 2, name: "Background" })).toBeInTheDocument();
		expect(cardIds(container)).toEqual([BACKDROP_MIDNIGHT.id, BACKDROP_DUSK_SKY.id]);
	});

	it("plates a background card with the Background type", () => {
		setCatalogueForTest(fixtureWithBackdrops());
		const { container } = render(ShopScreen);
		flushSync();
		setFeed("cheapest");

		const plate = cardFor(container, BACKDROP_MIDNIGHT.id).querySelector(".type-plate");
		expect(plate).toHaveAttribute("data-type", "background");
		expect(plate).toHaveTextContent("Background");
	});

	it("shows a background item as its art poster and buys it", async () => {
		shopMock.buy.mockImplementation(async (id: string): Promise<BuyResult> => {
			shopMock.owned.add(id);
			return { ok: true, balance: 1200 };
		});
		setCatalogueForTest(fixtureWithBackdrops());
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(cardFor(container, BACKDROP_MIDNIGHT.id));
		const poster = itemView(container).querySelector<HTMLImageElement>(".stage-poster");
		expect(poster?.getAttribute("src")).toContain("/assets/backdrops/midnight.png");

		await fireEvent.click(itemAction(container));
		const dialog = screen.getByRole("dialog");
		await fireEvent.click(within(dialog).getByRole("button", { name: "CONFIRM" }));

		await vi.waitFor(() =>
			expect(shopMock.buy).toHaveBeenCalledWith(BACKDROP_MIDNIGHT.id, expect.any(Number))
		);
		await vi.waitFor(() => expect(itemAction(container).dataset.state).toBe("owned"));
	});

	it("equips an owned background from the purchase modal", async () => {
		const equip = vi.spyOn(storeCosmetics, "equip").mockResolvedValue({ ok: true });
		shopMock.owned = new Set([...STARTERS, BACKDROP_MIDNIGHT.id]);
		setCatalogueForTest(fixtureWithBackdrops());
		const { container } = render(ShopScreen);
		flushSync();
		setFeed("cheapest");

		await fireEvent.click(cardFor(container, BACKDROP_MIDNIGHT.id));
		await fireEvent.click(itemAction(container));
		await fireEvent.click(within(screen.getByRole("dialog")).getByRole("button", { name: "Use" }));

		expect(equip).toHaveBeenCalledWith("background", BACKDROP_MIDNIGHT.id);
	});

	it("shows a Rules tile only when a rule set is for sale", () => {
		const { container } = render(ShopScreen);
		flushSync();
		expect(container.querySelector('.type-tile[data-type="rules"]')).toBeNull();
		cleanup();

		setRuleCatalogueForTest({ official: [], items: [RULE_ITEM] });
		const second = render(ShopScreen);
		flushSync();
		expect(typeTile(second.container, "rules")).toBeTruthy();
	});

	it("renders a rule-set card in the Rules type grid", async () => {
		setRuleCatalogueForTest({ official: [], items: [RULE_ITEM] });
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(typeTile(container, "rules"));

		const card = cardFor(container, RULE_ITEM.id);
		expect(card).toHaveTextContent("Party Rules");
		expect(card).toHaveTextContent("Mods: 2");
		expect(card).toHaveTextContent("250");
		expect(card.closest(".rule-set-card")).toBeTruthy();
	});

	it("hides starter, unlisted and out-of-window rule sets", async () => {
		const nowSeconds = Math.floor(Date.now() / 1000);
		setRuleCatalogueForTest({
			official: [],
			items: [
				RULE_ITEM,
				{ ...RULE_ITEM, id: "uni:rules_starter", starter: true },
				{ ...RULE_ITEM, id: "uni:rules_unlisted", unlisted: true },
				{ ...RULE_ITEM, id: "uni:rules_soon", available_from: nowSeconds + 3600 },
				{ ...RULE_ITEM, id: "uni:rules_past", available_until: nowSeconds - 3600 }
			]
		});
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(typeTile(container, "rules"));

		expect(cardIds(container)).toEqual([RULE_ITEM.id]);
	});

	it("shelves a Rules row after Popular and before the type rows", async () => {
		setRuleCatalogueForTest({ official: [], items: [RULE_ITEM] });
		const { container } = render(ShopScreen);
		flushSync();

		const ids = rowIds(container);
		expect(ids).toContain("rules");
		expect(ids.indexOf("rules")).toBeLessThan(ids.indexOf("type-avatar"));
		const rules = row(container, "rules");
		expect(within(rules).getByRole("heading", { name: "Rule sets" })).toBeInTheDocument();
		expect(cardFor(rules, RULE_ITEM.id).closest(".rule-set-card")).toBeTruthy();

		await fireEvent.click(rules.querySelector(".shelf-see-all")!);
		expect(screen.getByRole("heading", { level: 2, name: "Rules" })).toBeInTheDocument();
		expect(cardIds(container)).toEqual([RULE_ITEM.id]);
	});

	it("opens a Home Rules row card over the Rules grid", async () => {
		setRuleCatalogueForTest({ official: [], items: [RULE_ITEM] });
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(cardFor(row(container, "rules"), RULE_ITEM.id));

		const view = itemView(container);
		expect(within(view).getByRole("heading", { name: "Party Rules" })).toBeInTheDocument();

		storeNavContext.current?.onBack();
		flushSync();
		expect(screen.getByRole("heading", { level: 2, name: "Rules" })).toBeInTheDocument();
		expect(cardIds(container)).toEqual([RULE_ITEM.id]);
		await vi.waitFor(() => expect(document.activeElement).toBe(cardFor(container, RULE_ITEM.id)));
	});

	it("shows no Rules row and no RULESET hero without rule sets", () => {
		setCatalogueForTest(fixture({ curation: { hero: [RULE_ITEM.id, ...ALL_IDS], rows: [] } }));
		const { container } = render(ShopScreen);
		flushSync();

		expect(rowIds(container)).not.toContain("rules");
		expect(container.querySelector(`[data-hero-id="${RULE_ITEM.id}"]`)).toBeNull();
		expect(container.textContent).not.toContain("RULESET");
	});

	it("never shows a hidden, starter or unlisted rule set as a hero", () => {
		const hiddenRules = [
			{ ...RULE_ITEM, id: "uni:rules_hidden", hidden: true },
			{ ...RULE_ITEM, id: "uni:rules_starter", starter: true },
			{ ...RULE_ITEM, id: "uni:rules_unlisted", unlisted: true }
		];
		setRuleCatalogueForTest({ official: [], items: hiddenRules });
		setCatalogueForTest(
			fixture({ curation: { hero: [...hiddenRules.map((rule) => rule.id), ...ALL_IDS], rows: [] } })
		);
		const { container } = render(ShopScreen);
		flushSync();

		for (const rule of hiddenRules) {
			expect(container.querySelector(`[data-hero-id="${rule.id}"]`)).toBeNull();
		}
		expect(container.textContent).not.toContain("RULESET");
	});

	it("leads the hero with a curated rule set and opens it over the Rules grid", async () => {
		setRuleCatalogueForTest({ official: [], items: [RULE_ITEM] });
		setCatalogueForTest(fixture({ curation: { hero: [RULE_ITEM.id, ...ALL_IDS], rows: [] } }));
		const { container } = render(ShopScreen);
		flushSync();

		const hero = container.querySelector<HTMLElement>(`[data-hero-id="${RULE_ITEM.id}"]`)!;
		expect(hero.dataset.size).toBe("large");
		expect(hero).toHaveTextContent("[RULESET]");
		expect(hero).toHaveTextContent("250");

		const open = hero.querySelector<HTMLButtonElement>("button")!;
		open.focus();
		await fireEvent.click(open);

		const view = itemView(container);
		expect(within(view).getByRole("heading", { name: "Party Rules" })).toBeInTheDocument();

		storeNavContext.current?.onBack();
		flushSync();
		expect(screen.getByRole("heading", { level: 2, name: "Rules" })).toBeInTheDocument();
		expect(cardIds(container)).toEqual([RULE_ITEM.id]);
		await vi.waitFor(() => expect(document.activeElement).toBe(cardFor(container, RULE_ITEM.id)));
	});

	it("marks an owned rule set with an OWNED ribbon instead of a price", async () => {
		setRuleCatalogueForTest({ official: [], items: [RULE_ITEM] });
		shopMock.owned = new Set([...STARTERS, RULE_ITEM.id]);
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(typeTile(container, "rules"));

		const card = cardFor(container, RULE_ITEM.id);
		expect(within(card).getByText("OWNED")).toBeInTheDocument();
		expect(within(card).queryByText("250")).toBeNull();
	});

	it("opens a rule set in an item view with its mods and no stage", async () => {
		setRuleCatalogueForTest({ official: [], items: [RULE_ITEM] });
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(typeTile(container, "rules"));
		await fireEvent.click(cardFor(container, RULE_ITEM.id));

		const view = itemView(container);
		expect(within(view).getByRole("heading", { name: "Party Rules" })).toBeInTheDocument();
		expect(within(view).getByText("Progressive")).toBeInTheDocument();
		expect(view.querySelector(".item-stage")).toBeNull();
		expect(view.querySelector('[role="radiogroup"]')).toBeNull();
		expect(screen.queryByRole("dialog")).toBeNull();
	});

	it("shows a rule set in the purchase modal and lists its mods", async () => {
		setRuleCatalogueForTest({ official: [], items: [RULE_ITEM] });
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(typeTile(container, "rules"));
		const dialog = await openPurchase(container, RULE_ITEM.id);

		expect(within(dialog).getByRole("button", { name: "CONFIRM" })).toBeInTheDocument();
		expect(within(dialog).getByRole("button", { name: "CANCEL" })).toBeInTheDocument();
		expect(within(dialog).queryByRole("button", { name: "TRY ON" })).toBeNull();
		expect(within(dialog).queryByRole("button", { name: /use|equipped/i })).toBeNull();
		expect(within(dialog).getByText("Progressive")).toBeInTheDocument();
		expect(within(dialog).getByText("Draw Stacking")).toBeInTheDocument();
		expect(dialog.querySelector(".detail-art")).toBeNull();
	});

	it("buys a rule set and marks the card owned", async () => {
		setRuleCatalogueForTest({ official: [], items: [RULE_ITEM] });
		shopMock.buy.mockImplementation(async (id: string): Promise<BuyResult> => {
			shopMock.owned.add(id);
			shopMock.balance = 1250;
			return { ok: true, balance: 1250 };
		});
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(typeTile(container, "rules"));
		const dialog = await openPurchase(container, RULE_ITEM.id);
		await fireEvent.click(within(dialog).getByRole("button", { name: "CONFIRM" }));

		await vi.waitFor(() =>
			expect(shopMock.buy).toHaveBeenCalledWith(RULE_ITEM.id, expect.any(Number))
		);
		await vi.waitFor(() => expect(itemAction(container)).toHaveTextContent("OWNED"));
		await closeItemView(container);
		expect(within(cardFor(container, RULE_ITEM.id)).getByText("OWNED")).toBeInTheDocument();
	});

	it("marks owned items with an OWNED ribbon", () => {
		shopMock.owned = new Set([...STARTERS, "uni:hat_cap"]);
		const { container } = render(ShopScreen);
		flushSync();

		const shelf = row(container, "type-avatar");
		expect(within(shelf).getAllByText("OWNED")).toHaveLength(1);
		expect(within(cardFor(container, "uni:hat_cap")).getByText("OWNED")).toBeInTheDocument();
	});

	it("renders the marketplace card name, price and wishlist count", () => {
		const { container } = render(ShopScreen);
		flushSync();

		const card = cardFor(container, "uni:hat_cap");
		expect(card.querySelector(".marketplace-name")).toHaveTextContent("Cap");
		expect(card.querySelector(".marketplace-price")).toHaveTextContent("80");
		expect(
			card.querySelector('.marketplace-price [role="img"][aria-label="Blank"]')
		).toBeInTheDocument();
		expect(card.querySelector("[data-wishlist-count]")).toHaveAttribute("data-wishlist-count", "0");
		expect(card.querySelector('.type-plate[data-type="avatar"]')).toBeTruthy();
	});

	it("toggles the wishlist without opening the detail drawer", async () => {
		const { container } = render(ShopScreen);
		flushSync();

		const card = cardFor(container, "uni:hat_cap");
		const toggle = card.parentElement?.querySelector<HTMLElement>("[data-wishlist-toggle]");
		expect(toggle).toBeTruthy();
		expect(toggle?.getAttribute("aria-pressed")).toBe("false");
		// INFO: let the mount's wishlist fetch settle before the local toggle.
		await vi.waitFor(() => expect(shopMock.wishlist).toHaveBeenCalledTimes(2));

		await fireEvent.click(toggle!);

		expect(screen.queryByRole("dialog")).toBeNull();
		await vi.waitFor(() => expect(shopMock.toggleWishlist).toHaveBeenCalledWith("uni:hat_cap"));
		await vi.waitFor(() => expect(toggle?.getAttribute("aria-pressed")).toBe("true"));
	});

	it("hides the wishlist controls from guests on Home and in the grids", () => {
		storeAuth.isGuest = true;
		const { container } = render(ShopScreen);
		flushSync();

		expect(container.querySelectorAll("[data-item-id]").length).toBeGreaterThan(0);
		expect(container.querySelector("[data-wishlist-toggle]")).toBeNull();
		expect(container.querySelector("[data-wishlist-count]")).toBeNull();

		setFeed("cheapest");
		expect(container.querySelector("[data-wishlist-toggle]")).toBeNull();
	});

	it("filters a grid by rarity and name", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		await fireEvent.click(typeTile(container, "avatar"));

		const rarity = container.querySelector<HTMLSelectElement>('[data-filter="rarity"]')!;
		await fireEvent.change(rarity, { target: { value: "common" } });

		expect(cardIds(container)).toEqual(["uni:hat_cap", "uni:hat_float", "uni:eyes_wide"]);

		const name = container.querySelector<HTMLInputElement>('[data-filter="name"]')!;
		await fireEvent.input(name, { target: { value: "cap" } });

		expect(cardIds(container)).toEqual(["uni:hat_cap"]);
	});

	it("matches the name search without regard to accents or case", async () => {
		setRuleCatalogueForTest({ official: [], items: [RULE_ITEM] });
		const { container } = render(ShopScreen);
		flushSync();
		await fireEvent.click(typeTile(container, "rules"));

		const name = container.querySelector<HTMLInputElement>('[data-filter="name"]')!;
		await fireEvent.input(name, { target: { value: "PÄRTY" } });

		expect(cardIds(container)).toEqual([RULE_ITEM.id]);
	});

	it("sorts a type grid by price and by newest", async () => {
		const prices = [
			"uni:mask_bandit",
			"uni:body_scarf",
			"uni:motif_patches",
			"uni:set_suit",
			"uni:hat_cap",
			"uni:hat_float",
			"uni:eyes_wide"
		];
		setCatalogueForTest(
			fixtureWith({
				...Object.fromEntries(prices.map((id, index) => [id, { price: index + 1 }])),
				"uni:set_suit": { price: 4, added: isoFromNow(-1) },
				"uni:hat_cap": { price: 5, added: isoFromNow(-5) },
				"uni:hat_float": { price: 6, added: isoFromNow(-45) }
			})
		);
		const { container } = render(ShopScreen);
		flushSync();
		await fireEvent.click(typeTile(container, "avatar"));
		const sort = container.querySelector<HTMLSelectElement>('[data-filter="sort"]')!;

		await fireEvent.change(sort, { target: { value: "priceAsc" } });
		expect(cardIds(container)).toEqual([...prices, "uni:neon"]);

		await fireEvent.change(sort, { target: { value: "priceDesc" } });
		expect(cardIds(container)).toEqual([...[...prices].reverse(), "uni:neon"]);

		await fireEvent.change(sort, { target: { value: "newest" } });
		expect(cardIds(container).slice(0, 3)).toEqual([
			"uni:set_suit",
			"uni:hat_cap",
			"uni:hat_float"
		]);
	});

	it("keeps the sort control off the feeds that own their order", () => {
		const { container } = render(ShopScreen);
		flushSync();
		setFeed("cheapest");

		expect(container.querySelector('[data-filter="sort"]')).toBeNull();
	});

	it("resets the sort to popular when another feed is picked", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		await fireEvent.click(typeTile(container, "avatar"));
		const sort = container.querySelector<HTMLSelectElement>('[data-filter="sort"]')!;
		await fireEvent.change(sort, { target: { value: "priceDesc" } });

		setFeed("cheapest");
		setFeed("home");
		await fireEvent.click(typeTile(container, "avatar"));

		expect(container.querySelector<HTMLSelectElement>('[data-filter="sort"]')!.value).toBe(
			"popular"
		);
		expect(cardIds(container)).toEqual([...AVATAR_TYPE_IDS, "uni:neon"]);
	});

	it("moves focus to the grid title after a type tile opens it", async () => {
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(typeTile(container, "avatar"));

		const title = screen.getByRole("heading", { level: 2, name: "Avatar" });
		await vi.waitFor(() => expect(document.activeElement).toBe(title));
	});

	it("moves focus to the grid title after See all opens a feed", async () => {
		setCatalogueForTest(fixtureWith({ "uni:hat_cap": { added: isoFromNow(-2) } }));
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(row(container, "new").querySelector(".shelf-see-all")!);

		const title = screen.getByRole("heading", { level: 2, name: "New" });
		await vi.waitFor(() => expect(document.activeElement).toBe(title));
	});

	it("clears the rarity and name filters when another feed is picked", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		setFeed("cheapest");

		const rarity = container.querySelector<HTMLSelectElement>('[data-filter="rarity"]')!;
		await fireEvent.change(rarity, { target: { value: "epic" } });
		const name = container.querySelector<HTMLInputElement>('[data-filter="name"]')!;
		await fireEvent.input(name, { target: { value: "zzz" } });
		expect(cardIds(container)).toEqual([]);

		setFeed("popular");

		expect(container.querySelector<HTMLInputElement>('[data-filter="name"]')!.value).toBe("");
		expect(container.querySelector<HTMLSelectElement>('[data-filter="rarity"]')!.value).toBe("all");
		expect(cardIds(container)).toEqual(FOR_SALE_IDS);
	});

	it("says no items match when the filters empty a full grid", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		setFeed("cheapest");

		const name = container.querySelector<HTMLInputElement>('[data-filter="name"]')!;
		await fireEvent.input(name, { target: { value: "zzz" } });

		expect(cardIds(container)).toEqual([]);
		expect(screen.getByText("No items match.")).toBeInTheDocument();
	});

	it("moves between grid cards with the arrow keys", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		setFeed("cheapest");

		const cards = container.querySelectorAll<HTMLElement>("[data-item-id]");
		expect(cards[0].tabIndex).toBe(0);
		cards[0].focus();
		await fireEvent.keyDown(cards[0], { key: "ArrowRight" });

		expect(document.activeElement).toBe(cards[1]);
	});

	it("opens the item view when a card is selected and hides the feed", async () => {
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(cardFor(container, "uni:hat_cap"));

		const view = itemView(container);
		expect(within(view).getByRole("heading", { name: "Cap" })).toBeInTheDocument();
		expect(view.querySelector(".item-stage")).toBeTruthy();
		expect(feedShown(container)).toBe(false);
		expect(screen.queryByRole("dialog")).toBeNull();
	});

	it("never renders the grey preview panel", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		expect(container.querySelector(".shop-preview")).toBeNull();

		await fireEvent.click(cardFor(container, "uni:hat_cap"));
		expect(container.querySelector(".shop-preview")).toBeNull();
		expect(shopSource).not.toMatch(/shop-preview|AvatarStage/);
	});

	it("opens the purchase modal over the item view from Buy", async () => {
		const { container } = render(ShopScreen);
		flushSync();

		const dialog = await openPurchase(container, "uni:hat_cap");

		expect(within(dialog).getByRole("button", { name: "CONFIRM" })).toBeInTheDocument();
		expect(within(dialog).getByRole("button", { name: "CANCEL" })).toBeInTheDocument();
		expect(within(dialog).getByText("Cap")).toBeInTheDocument();
		expect(itemView(container)).toBeInTheDocument();
	});

	it("closes the modal without buying on cancel and keeps the item view", async () => {
		const { container } = render(ShopScreen);
		flushSync();

		const dialog = await openPurchase(container, "uni:hat_cap");
		await fireEvent.click(within(dialog).getByRole("button", { name: "CANCEL" }));

		expect(screen.queryByRole("dialog")).toBeNull();
		expect(shopMock.buy).not.toHaveBeenCalled();
		expect(itemAction(container).dataset.state).toBe("buy");
	});

	it("returns focus to the card when the item view closes", async () => {
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(
			row(container, "type-avatar").querySelector('[data-item-id="uni:hat_cap"]')!
		);
		await closeItemView(container);

		expect(container.querySelector(".item-view")).toBeNull();
		await vi.waitFor(() =>
			expect(document.activeElement).toBe(
				row(container, "type-avatar").querySelector('[data-item-id="uni:hat_cap"]')
			)
		);
	});

	it("returns focus to the hero that opened the item view", async () => {
		const { container } = render(ShopScreen);
		flushSync();

		const hero = container.querySelector<HTMLElement>('[data-hero-id="uni:hat_cap"] button')!;
		hero.focus();
		await fireEvent.click(hero);
		await closeItemView(container);

		await vi.waitFor(() =>
			expect(document.activeElement).toBe(
				container.querySelector('[data-hero-id="uni:hat_cap"] button')
			)
		);
	});

	it("buys an item, shows it owned in the item view and marks the card owned", async () => {
		shopMock.buy.mockImplementation(async (id: string): Promise<BuyResult> => {
			shopMock.owned.add(id);
			shopMock.balance = 1420;
			return { ok: true, balance: 1420 };
		});
		const { container } = render(ShopScreen);
		flushSync();

		const dialog = await openPurchase(container, "uni:hat_cap");
		await fireEvent.click(within(dialog).getByRole("button", { name: "CONFIRM" }));

		await vi.waitFor(() =>
			expect(shopMock.buy).toHaveBeenCalledWith("uni:hat_cap", expect.any(Number))
		);
		await vi.waitFor(() => expect(screen.queryByRole("dialog")).toBeNull());
		expect(itemAction(container)).toHaveTextContent("OWNED");
		expect(itemAction(container).dataset.state).toBe("owned");

		await closeItemView(container);
		expect(within(row(container, "type-avatar")).getAllByText("OWNED")).toHaveLength(1);
		expect(within(cardFor(container, "uni:hat_cap")).getByText("OWNED")).toBeInTheDocument();
	});

	it("shows the failure reason and leaves the modal open when a buy fails", async () => {
		shopMock.buy.mockResolvedValue({ ok: false, reason: "insufficient_cash" });
		const { container } = render(ShopScreen);
		flushSync();

		const dialog = await openPurchase(container, "uni:set_suit");
		await fireEvent.click(within(dialog).getByRole("button", { name: "CONFIRM" }));

		await vi.waitFor(() =>
			expect(within(dialog).getByRole("alert")).toHaveTextContent("Not enough Blank.")
		);
		expect(screen.getByRole("dialog")).toBeInTheDocument();
		expect(container.querySelector("[data-balance]")).toBeNull();
	});

	it("shows the network reason and leaves the card unowned", async () => {
		shopMock.buy.mockResolvedValue({ ok: false, reason: "network" });
		const { container } = render(ShopScreen);
		flushSync();

		const dialog = await openPurchase(container, "uni:hat_cap");
		await fireEvent.click(within(dialog).getByRole("button", { name: "CONFIRM" }));

		await vi.waitFor(() =>
			expect(within(dialog).getByRole("alert")).toHaveTextContent(/could not reach/i)
		);
		expect(container.querySelector("[data-balance]")).toBeNull();
		expect(itemAction(container).dataset.state).toBe("buy");

		await fireEvent.click(within(dialog).getByRole("button", { name: "CANCEL" }));
		await closeItemView(container);
		expect(within(row(container, "type-avatar")).queryAllByText("OWNED")).toHaveLength(0);
	});

	it("fetches the account economy once on mount", async () => {
		render(ShopScreen);
		flushSync();

		await vi.waitFor(() => expect(shopMock.fetchMine).toHaveBeenCalledTimes(1));
	});

	it("does not fetch the economy for a guest", () => {
		storeAuth.isGuest = true;
		render(ShopScreen);
		flushSync();

		expect(shopMock.fetchMine).not.toHaveBeenCalled();
	});

	it("sends an expired session to login instead of a blank shop", async () => {
		shopMock.fetchMine.mockImplementation(async () => {
			shopMock.needsLogin = true;
		});
		render(ShopScreen);
		flushSync();

		await vi.waitFor(() => expect(storeNavigation.gotoAuth).toHaveBeenCalledWith("login"));
	});

	it("leads the hero row with the first featured item", () => {
		setCatalogueForTest(
			fixture({ curation: { hero: ["uni:hat_cap", "uni:mask_bandit"], rows: [] } })
		);
		const { container } = render(ShopScreen);
		flushSync();
		expect(container.querySelector("[data-featured-id]")?.getAttribute("data-featured-id")).toBe(
			"uni:hat_cap"
		);
	});

	it("renders no heroes and no rows when the catalogue has no items", () => {
		const starterPalettes = avatarFixture().palettes.filter((palette) => palette.starter);
		setCatalogueForTest(
			fixture({ curation: { hero: [], rows: [] }, items: [], palettes: starterPalettes })
		);
		const { container } = render(ShopScreen);
		flushSync();

		expect(container.querySelector("[data-featured-id]")).toBeNull();
		expect(container.querySelector(".hero-row")).toBeNull();
		expect(rowIds(container)).toEqual([]);
		expect(container.querySelector(".type-tiles")).toBeTruthy();
	});

	it("shows the featured item worn on the hero preview", () => {
		setCatalogueForTest(fixture({ curation: { hero: ["uni:hat_cap"], rows: [] } }));
		render(ShopScreen);
		flushSync();

		expect(bakedSets).toContainEqual(
			expect.objectContaining({
				slots: expect.objectContaining({
					eyes: expect.anything(),
					head_top: expect.objectContaining({ item: "uni:hat_cap" })
				})
			})
		);
	});

	it("wears the item on the visit's saved look in the On me stage", async () => {
		storeAvatar.loadout = {
			shape: "uni:tall",
			skin: "basic:green",
			slots: {
				eyes: { item: "uni:eyes_wide", colours: [] },
				head_top: { item: "uni:hat_cap", colours: [] }
			}
		};
		const { container } = render(ShopScreen);
		flushSync();

		// INFO: a refetch that replaces the saved look must not move the base.
		storeAvatar.loadout = {
			shape: "uni:round",
			skin: "basic:red",
			slots: {}
		};
		flushSync();

		await fireEvent.click(cardFor(container, "uni:mask_bandit"));
		await fireEvent.click(within(itemView(container)).getByRole("radio", { name: "On me" }));

		await vi.waitFor(() =>
			expect(bakedSets.at(-1)).toEqual(
				expect.objectContaining({
					shape: "uni:round",
					skin: "basic:green",
					slots: expect.objectContaining({
						eyes: expect.objectContaining({ item: "uni:eyes_wide" })
					})
				})
			)
		);
		expect(bakedSets).not.toContainEqual(expect.objectContaining({ skin: "basic:red" }));
	});

	it("opens the item view from a hero", async () => {
		setCatalogueForTest(fixture({ curation: { hero: ["uni:hat_cap"], rows: [] } }));
		const { container } = render(ShopScreen);
		flushSync();

		const hero = container.querySelector<HTMLElement>('[data-hero-id="uni:hat_cap"]')!;
		await fireEvent.click(within(hero).getByRole("button", { name: "Cap" }));

		const view = itemView(container);
		expect(within(view).getByRole("heading", { name: "Cap" })).toBeInTheDocument();
		expect(view.querySelector('.item-stage[data-mode="isolated"]')).toBeTruthy();
		expect(screen.queryByRole("dialog")).toBeNull();
	});

	it("renders no TRY ON button anywhere", async () => {
		const { container } = render(ShopScreen);
		flushSync();

		expect(screen.queryByRole("button", { name: /try on/i })).toBeNull();

		await fireEvent.click(cardFor(container, "uni:hat_cap"));
		expect(screen.queryByRole("button", { name: /try on/i })).toBeNull();
	});

	it("shows a guest the item view without a wishlist toggle but with Buy", async () => {
		storeAuth.isGuest = true;
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(cardFor(container, "uni:hat_cap"));

		expect(itemView(container).querySelector(".wishlist-toggle")).toBeNull();
		await fireEvent.click(itemAction(container));
		expect(screen.getByRole("dialog")).toBeInTheDocument();
	});

	it("shows the wishlist toggle in the item view to a signed-in viewer", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		await vi.waitFor(() => expect(shopMock.wishlist).toHaveBeenCalledTimes(2));

		await fireEvent.click(cardFor(container, "uni:hat_cap"));
		const toggle = itemView(container).querySelector<HTMLElement>(".wishlist-toggle")!;
		expect(toggle.getAttribute("aria-pressed")).toBe("false");

		await fireEvent.click(toggle);

		await vi.waitFor(() => expect(shopMock.toggleWishlist).toHaveBeenCalledWith("uni:hat_cap"));
		await vi.waitFor(() => expect(toggle.getAttribute("aria-pressed")).toBe("true"));
	});

	it("shows Register instead of CONFIRM for a guest", async () => {
		storeAuth.isGuest = true;
		const { container } = render(ShopScreen);
		flushSync();

		const dialog = await openPurchase(container, "uni:hat_cap");

		expect(within(dialog).queryByRole("button", { name: "CONFIRM" })).toBeNull();
		await fireEvent.click(within(dialog).getByRole("button", { name: "Register" }));

		await vi.waitFor(() => expect(storeNavigation.gotoAuth).toHaveBeenCalledWith("register"));
		expect(shopMock.buy).not.toHaveBeenCalled();
	});

	it("keeps the storefront base when a purchase succeeds", async () => {
		storeAvatar.loadout = {
			shape: "uni:tall",
			skin: "basic:green",
			slots: { eyes: { item: "uni:eyes_wide", colours: [] } }
		};
		shopMock.buy.mockImplementation(async (id: string): Promise<BuyResult> => {
			shopMock.owned.add(id);
			return { ok: true, balance: 1420 };
		});
		const { container } = render(ShopScreen);
		flushSync();

		const dialog = await openPurchase(container, "uni:hat_cap");
		await fireEvent.click(within(dialog).getByRole("button", { name: "CONFIRM" }));
		await vi.waitFor(() =>
			expect(shopMock.buy).toHaveBeenCalledWith("uni:hat_cap", expect.any(Number))
		);

		// INFO: a refetch that replaces the saved look must not move the base.
		storeAvatar.loadout = { shape: "uni:round", skin: "basic:red", slots: {} };
		flushSync();
		await fireEvent.click(within(itemView(container)).getByRole("radio", { name: "On me" }));

		await vi.waitFor(() =>
			expect(bakedSets.at(-1)).toEqual(
				expect.objectContaining({
					shape: "uni:round",
					skin: "basic:green",
					slots: expect.objectContaining({
						eyes: expect.objectContaining({ item: "uni:eyes_wide" })
					})
				})
			)
		);
	});

	it("lays the shell out as one full-width column", () => {
		// jsdom has no layout, so the rules are pinned in the component source.
		expect(shopSource).not.toMatch(/grid-template-columns/);
		expect(shopSource).not.toMatch(/minmax\(14rem/);
	});

	it("keeps a rule-set card square with the strip overlaid", () => {
		expect(ruleSetSource).toMatch(
			/\.rule-set-card-open :global\(\.rarity-frame\)\s*\{[^}]*aspect-ratio:\s*1/
		);
		expect(ruleSetSource).toMatch(/\.rule-set-footer\s*\{[^}]*position:\s*absolute/);
	});

	it("shows each paid palette as one card with its colors in the Avatar grid", async () => {
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(typeTile(container, "avatar"));

		const palettes = [...container.querySelectorAll<HTMLElement>(".palette-card")];
		expect(palettes.map((card) => card.dataset.itemId)).toEqual(["uni:neon"]);
		const cells = [
			...cardFor(container, "uni:neon").querySelectorAll<HTMLElement>(".palette-cell")
		];
		expect(cells.map((cell) => cell.dataset.hex)).toEqual(["#ff2d95", "#00e5ff"]);
		expect(screen.getByText("250")).toBeInTheDocument();
	});

	it("prices a palette card at the palette price and marks an owned one", async () => {
		shopMock.owned = new Set([...STARTERS, "uni:neon"]);
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(typeTile(container, "avatar"));

		expect(within(cardFor(container, "uni:neon")).getByText("OWNED")).toBeInTheDocument();
	});

	it("shows a Palettes row on Home while a palette is for sale", () => {
		const { container } = render(ShopScreen);
		flushSync();

		expect(rowIds(container)).toContain("palettes");
		const palettes = row(container, "palettes");
		expect(within(palettes).getByRole("heading", { name: "Palettes" })).toBeInTheDocument();
		expect(
			[...palettes.querySelectorAll<HTMLElement>(".palette-card")].map(
				(card) => card.dataset.itemId
			)
		).toEqual(["uni:neon"]);
	});

	it("hides the Palettes row when every palette is owned", () => {
		shopMock.owned = new Set([...STARTERS, "uni:neon"]);
		const { container } = render(ShopScreen);
		flushSync();

		expect(rowIds(container)).not.toContain("palettes");
	});

	it("opens the Avatar grid with its palettes from the Palettes row's See all", async () => {
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(row(container, "palettes").querySelector(".shelf-see-all")!);

		expect(screen.getByRole("heading", { level: 2, name: "Avatar" })).toBeInTheDocument();
		expect(container.querySelector('.palette-card[data-item-id="uni:neon"]')).toBeTruthy();
	});

	it("opens the palette view from a grid card in place of the feed", async () => {
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(typeTile(container, "avatar"));
		await fireEvent.click(cardFor(container, "uni:neon"));

		const view = paletteView(container);
		expect(view.querySelector('[data-mode="cycle"]')).toBeTruthy();
		expect(within(view).getByRole("heading", { level: 2, name: "Neon" })).toBeInTheDocument();
		expect(container.querySelector(".shop-main")?.getAttribute("data-shop-view")).toBe("palette");
		expect(feedShown(container)).toBe(false);
		expect(screen.queryByRole("dialog")).toBeNull();
		expect(storeNavContext.current?.activeId).toBeNull();
	});

	it("opens the palette view from the Home row and returns focus to the card", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		const card = row(container, "palettes").querySelector<HTMLElement>(".palette-card")!;
		card.focus();

		await fireEvent.click(card);
		expect(paletteView(container)).toBeInTheDocument();

		await fireEvent.click(
			within(paletteView(container)).getByRole("button", { name: "Back to shop" })
		);
		expect(container.querySelector(".palette-view")).toBeNull();
		await vi.waitFor(() =>
			expect(document.activeElement).toBe(row(container, "palettes").querySelector(".palette-card"))
		);
	});

	it("opens a palette at the top of every scroller and restores the list on close", async () => {
		const shell = document.createElement("div");
		document.body.append(shell);
		const { container } = render(ShopScreen, { target: shell });
		flushSync();
		const screenEl = container.querySelector<HTMLElement>(".shop-screen")!;
		shell.scrollTop = 80;
		screenEl.scrollTop = 140;

		await fireEvent.click(row(container, "palettes").querySelector(".palette-card")!);
		flushSync();
		expect(shell.scrollTop).toBe(0);
		expect(screenEl.scrollTop).toBe(0);

		await fireEvent.click(
			within(paletteView(container)).getByRole("button", { name: "Back to shop" })
		);
		await tick();
		expect(shell.scrollTop).toBe(80);
		expect(screenEl.scrollTop).toBe(140);
		shell.remove();
	});

	it("buys a palette from its view and shows it owned", async () => {
		shopMock.buy.mockImplementation(async (id: string): Promise<BuyResult> => {
			shopMock.owned.add(id);
			shopMock.balance = 1250;
			return { ok: true, balance: 1250 };
		});
		const { container } = render(ShopScreen);
		flushSync();

		const dialog = await openPalettePurchase(container);
		expect(within(dialog).getByRole("heading", { name: "Neon" })).toBeInTheDocument();
		expect(dialog.querySelector("[data-purchase-price]")).toHaveTextContent("250");
		expect(dialog.querySelector("[data-purchase-balance-after]")).toHaveTextContent("1250");
		await fireEvent.click(within(dialog).getByRole("button", { name: "CONFIRM" }));

		await vi.waitFor(() =>
			expect(shopMock.buy).toHaveBeenCalledWith("uni:neon", expect.any(Number))
		);
		await vi.waitFor(() => expect(screen.queryByRole("dialog")).toBeNull());
		expect(paletteAction(container)).toHaveTextContent("OWNED");
		expect(paletteAction(container)).toBeDisabled();

		await fireEvent.click(
			within(paletteView(container)).getByRole("button", { name: "Back to shop" })
		);
		expect(rowIds(container)).not.toContain("palettes");
		await fireEvent.click(typeTile(container, "avatar"));
		expect(within(cardFor(container, "uni:neon")).getByText("OWNED")).toBeInTheDocument();
	});

	it("moves focus to the first shelf card once the bought palette's row is gone", async () => {
		shopMock.buy.mockImplementation(async (id: string): Promise<BuyResult> => {
			shopMock.owned.add(id);
			return { ok: true, balance: 1250 };
		});
		const { container } = render(ShopScreen);
		flushSync();
		row(container, "palettes").querySelector<HTMLElement>(".palette-card")!.focus();

		const dialog = await openPalettePurchase(container);
		await fireEvent.click(within(dialog).getByRole("button", { name: "CONFIRM" }));
		await vi.waitFor(() => expect(screen.queryByRole("dialog")).toBeNull());
		await fireEvent.click(
			within(paletteView(container)).getByRole("button", { name: "Back to shop" })
		);

		expect(rowIds(container)).not.toContain("palettes");
		const firstCard = container.querySelector('[data-row-id] [data-item-id][tabindex="0"]');
		expect(firstCard).toBeTruthy();
		await vi.waitFor(() => expect(document.activeElement).toBe(firstCard));
	});

	it("keeps the palette modal open with the reason when a buy fails", async () => {
		shopMock.buy.mockResolvedValue({ ok: false, reason: "insufficient_cash" });
		const { container } = render(ShopScreen);
		flushSync();

		const dialog = await openPalettePurchase(container);
		await fireEvent.click(within(dialog).getByRole("button", { name: "CONFIRM" }));

		await vi.waitFor(() =>
			expect(within(dialog).getByRole("alert")).toHaveTextContent("Not enough Blank.")
		);
		expect(screen.getByRole("dialog")).toBeInTheDocument();
		expect(paletteAction(container).dataset.state).toBe("buy");
	});

	it("shows a guest the palette and Register in its modal", async () => {
		storeAuth.isGuest = true;
		const { container } = render(ShopScreen);
		flushSync();

		const dialog = await openPalettePurchase(container);
		expect(within(dialog).queryByRole("button", { name: "CONFIRM" })).toBeNull();
		await fireEvent.click(within(dialog).getByRole("button", { name: "Register" }));

		expect(storeNavigation.gotoAuth).toHaveBeenCalledWith("register");
		expect(shopMock.buy).not.toHaveBeenCalled();
	});

	it("has no per-swatch purchase left", async () => {
		expect(shopSource).not.toContain("buySwatch");
		expect(shopSource).not.toContain("PaletteDetail");

		const { container } = render(ShopScreen);
		flushSync();
		await fireEvent.click(row(container, "palettes").querySelector(".palette-card")!);

		expect(container.querySelector(".palette-detail")).toBeNull();
		expect(container.querySelector("[data-swatch-id]")).toBeNull();
	});

	it("keeps the item view open when the locale changes", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		await fireEvent.click(cardFor(container, "uni:hat_cap"));

		try {
			await storeI18n.setLocale("it");
			flushSync();

			expect(itemView(container)).toBeInTheDocument();
			expect(itemView(container).querySelector(".item-stage")).toBeTruthy();
			expect(feedShown(container)).toBe(false);
		} finally {
			await storeI18n.setLocale("en");
		}
	});
});

describe("ShopScreen nav context", () => {
	const SHOP_FEED_IDS = ["home", "new", "popular", "sale", "cheapest", "wishlist", "get_blanks"];

	beforeEach(() => {
		storeShopSpace.feed = "home";
		storeShopSpace.remember("collection");
		storeNavContext.current = undefined;
		storeNavigation.back.mockReset();
	});

	it("registers the shop feeds and remembers the shop tab on mount", () => {
		render(ShopScreen);
		flushSync();

		expect(storeNavContext.current?.items.map((item) => item.id)).toEqual(SHOP_FEED_IDS);
		expect(storeNavContext.current?.activeId).toBe("home");
		expect(storeShopSpace.lastTab).toBe("shop");
	});

	it("selecting a feed stores it and marks it active", () => {
		render(ShopScreen);
		flushSync();

		storeNavContext.current?.onSelect("sale");
		flushSync();

		expect(storeShopSpace.feed).toBe("sale");
		expect(storeNavContext.current?.activeId).toBe("sale");
	});

	it("opens the Get Blanks sheet from the nav and keeps the feed", () => {
		const openSheet = vi.spyOn(storeBlanks, "openSheet").mockResolvedValue(undefined);
		render(ShopScreen);
		flushSync();

		storeNavContext.current?.onSelect("get_blanks");
		flushSync();

		expect(openSheet).toHaveBeenCalledOnce();
		expect(storeShopSpace.feed).toBe("home");
		expect(storeNavContext.current?.activeId).toBe("home");
		openSheet.mockRestore();
	});

	it("leaves Get Blanks out of the nav for a guest", () => {
		storeAuth.isGuest = true;
		render(ShopScreen);
		flushSync();

		expect(storeNavContext.current?.items.map((item) => item.id)).not.toContain("get_blanks");
		storeAuth.isGuest = false;
	});

	it("goes back through the navigation store from Home", () => {
		render(ShopScreen);
		flushSync();

		storeNavContext.current?.onBack();

		expect(storeNavigation.back).toHaveBeenCalledOnce();
	});

	it("goes back from a type grid to Home without leaving the Shop", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		await fireEvent.click(container.querySelector('.type-tile[data-type="avatar"]')!);
		expect(container.querySelector("[data-hero-id]")).toBeNull();

		storeNavContext.current?.onBack();
		flushSync();

		expect(storeNavigation.back).not.toHaveBeenCalled();
		expect(storeShopSpace.feed).toBe("home");
		expect(container.querySelector("[data-hero-id]")).toBeTruthy();
		await vi.waitFor(() =>
			expect(container.querySelector(".shop-main")?.contains(document.activeElement)).toBe(true)
		);
	});

	it("goes back from a themed row grid to Home without leaving the Shop", async () => {
		setCatalogueForTest(
			fixture({ curation: { hero: [], rows: [{ title: "Hat week", itemIds: ["uni:hat_cap"] }] } })
		);
		const { container } = render(ShopScreen);
		flushSync();
		await fireEvent.click(container.querySelector('[data-row-id="theme-0"] .shelf-see-all')!);

		storeNavContext.current?.onBack();
		flushSync();

		expect(storeNavigation.back).not.toHaveBeenCalled();
		expect(container.querySelector('[data-row-id="theme-0"]')).toBeTruthy();
	});

	it("marks no feed active while a type grid is open", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		expect(storeNavContext.current?.activeId).toBe("home");

		await fireEvent.click(container.querySelector('.type-tile[data-type="avatar"]')!);

		expect(storeNavContext.current?.activeId).toBeNull();
	});

	it("opens an item at the top of every scroller and restores the list on close", async () => {
		const shell = document.createElement("div");
		document.body.append(shell);
		const { container } = render(ShopScreen, { target: shell });
		flushSync();
		const screenEl = container.querySelector<HTMLElement>(".shop-screen")!;
		shell.scrollTop = 120;
		screenEl.scrollTop = 215;

		await fireEvent.click(cardFor(container, "uni:hat_cap"));
		flushSync();

		expect(shell.scrollTop).toBe(0);
		expect(screenEl.scrollTop).toBe(0);
		expect(itemView(container).querySelector<HTMLElement>(".view-scroll")!.scrollTop).toBe(0);

		await closeItemView(container);
		await tick();

		expect(shell.scrollTop).toBe(120);
		expect(screenEl.scrollTop).toBe(215);
		shell.remove();
	});

	it("closes the item view on Back, then leaves the Shop on a second Back", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		await fireEvent.click(cardFor(container, "uni:hat_cap"));

		storeNavContext.current?.onBack();
		flushSync();

		expect(storeNavigation.back).not.toHaveBeenCalled();
		expect(container.querySelector(".item-view")).toBeNull();
		expect(container.querySelector("[data-hero-id]")).toBeTruthy();

		storeNavContext.current?.onBack();

		expect(storeNavigation.back).toHaveBeenCalledOnce();
	});

	it("goes back from the item purchase modal, then the item view", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		await openPurchase(container, "uni:hat_cap");

		storeNavContext.current?.onBack();
		flushSync();
		expect(screen.queryByRole("dialog")).toBeNull();
		expect(itemView(container)).toBeInTheDocument();
		expect(shopMock.buy).not.toHaveBeenCalled();

		storeNavContext.current?.onBack();
		flushSync();
		expect(container.querySelector(".item-view")).toBeNull();
		expect(container.querySelector("[data-hero-id]")).toBeTruthy();
		expect(storeNavigation.back).not.toHaveBeenCalled();
	});

	it("goes back from an item view opened in a type grid to that grid", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		await fireEvent.click(container.querySelector('.type-tile[data-type="avatar"]')!);
		await fireEvent.click(cardFor(container, "uni:hat_cap"));

		storeNavContext.current?.onBack();
		flushSync();

		expect(storeNavigation.back).not.toHaveBeenCalled();
		expect(container.querySelector(".item-view")).toBeNull();
		expect(screen.getByRole("heading", { level: 2, name: "Avatar" })).toBeInTheDocument();
		expect(container.querySelector("[data-hero-id]")).toBeNull();
		await vi.waitFor(() => expect(document.activeElement).toBe(cardFor(container, "uni:hat_cap")));
	});

	it("closes the item view when a feed is picked", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		await fireEvent.click(cardFor(container, "uni:hat_cap"));

		storeNavContext.current?.onSelect("cheapest");
		flushSync();

		expect(container.querySelector(".item-view")).toBeNull();
		expect(screen.queryByRole("dialog")).toBeNull();
		expect(screen.getByRole("heading", { level: 2, name: "Cheapest" })).toBeInTheDocument();
	});

	it("closes the purchase modal too when a feed is picked", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		await openPurchase(container, "uni:hat_cap");

		storeNavContext.current?.onSelect("sale");
		flushSync();

		expect(container.querySelector(".item-view")).toBeNull();
		expect(screen.queryByRole("dialog")).toBeNull();
	});

	it("marks no feed active while an item view is open", async () => {
		const { container } = render(ShopScreen);
		flushSync();

		await fireEvent.click(cardFor(container, "uni:hat_cap"));
		expect(storeNavContext.current?.activeId).toBeNull();

		storeNavContext.current?.onBack();
		flushSync();
		expect(storeNavContext.current?.activeId).toBe("home");
	});

	it("goes back from the palette modal, then the palette view, then leaves", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		await openPalettePurchase(container);

		storeNavContext.current?.onBack();
		flushSync();
		expect(screen.queryByRole("dialog")).toBeNull();
		expect(container.querySelector(".palette-view")).toBeTruthy();

		storeNavContext.current?.onBack();
		flushSync();
		expect(container.querySelector(".palette-view")).toBeNull();
		expect(row(container, "palettes")).toBeTruthy();
		expect(storeNavigation.back).not.toHaveBeenCalled();

		storeNavContext.current?.onBack();
		expect(storeNavigation.back).toHaveBeenCalledOnce();
	});

	it("goes back from a palette view opened in a type grid to that grid", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		await fireEvent.click(container.querySelector('.type-tile[data-type="avatar"]')!);
		const rarity = container.querySelector<HTMLSelectElement>('[data-filter="rarity"]')!;
		await fireEvent.change(rarity, { target: { value: "epic" } });
		const name = container.querySelector<HTMLInputElement>('[data-filter="name"]')!;
		await fireEvent.input(name, { target: { value: "neo" } });
		expect(cardIds(container)).toEqual(["uni:neon"]);
		await fireEvent.click(cardFor(container, "uni:neon"));

		storeNavContext.current?.onBack();
		flushSync();

		expect(container.querySelector(".palette-view")).toBeNull();
		expect(screen.getByRole("heading", { level: 2, name: "Avatar" })).toBeInTheDocument();
		expect(container.querySelector<HTMLSelectElement>('[data-filter="rarity"]')!.value).toBe(
			"epic"
		);
		expect(container.querySelector<HTMLInputElement>('[data-filter="name"]')!.value).toBe("neo");
		expect(cardIds(container)).toEqual(["uni:neon"]);

		storeNavContext.current?.onBack();
		flushSync();
		expect(storeNavigation.back).not.toHaveBeenCalled();
		expect(container.querySelector("[data-hero-id]")).toBeTruthy();
	});

	it("closes the palette view and its modal when a feed is picked", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		await openPalettePurchase(container);

		storeNavContext.current?.onSelect("sale");
		flushSync();

		expect(container.querySelector(".palette-view")).toBeNull();
		expect(screen.queryByRole("dialog")).toBeNull();
		expect(screen.getByRole("heading", { level: 2, name: "Sale" })).toBeInTheDocument();
	});

	it("lifts the pane above the shell bar while a preview is fullscreen", () => {
		// INFO: the pane is its own stacking context, so a fullscreen overlay's
		// higher z-index is still capped under the shell top bar and its close
		// control cannot be reached. The pane lifts only while one is open.
		expect(shopSource).toMatch(
			/\.shop-screen:has\(:global\(\.is-fullscreen\)\)\s+\.shop-main\s*\{[^}]*z-index:\s*300/
		);
	});

	it("clears the nav context on unmount", () => {
		const { unmount } = render(ShopScreen);
		flushSync();

		unmount();

		expect(storeNavContext.current).toBeUndefined();
	});
});

describe("ShopScreen search", () => {
	beforeEach(() => {
		storeNavContext.current = undefined;
		storeNavigation.back.mockReset();
	});

	function searchDialog(): HTMLElement {
		return screen.getByRole("dialog", { name: "Search the shop" });
	}

	function searchResultIds(): string[] {
		return [
			...searchDialog().querySelectorAll<HTMLElement>("[data-search-results] [data-item-id]")
		].map((card) => card.dataset.itemId!);
	}

	async function openSearch(): Promise<void> {
		storeNavContext.current?.search?.onOpen();
		flushSync();
		await tick();
	}

	async function search(text: string): Promise<void> {
		const field = searchDialog().querySelector<HTMLInputElement>("[data-search-input]")!;
		await fireEvent.input(field, { target: { value: text } });
	}

	it("offers a search in the nav context", () => {
		render(ShopScreen);
		flushSync();

		expect(storeNavContext.current?.search?.label).toBe("Search");
		expect(screen.queryByRole("dialog")).toBeNull();
	});

	it("opens the overlay with the visible items and rule sets", async () => {
		setRuleCatalogueForTest({ official: [], items: [RULE_ITEM] });
		render(ShopScreen);
		flushSync();
		await openSearch();

		expect(searchResultIds().sort()).toEqual([...FOR_SALE_IDS, RULE_ITEM.id].sort());
	});

	it("never finds a secret or hidden item by its name", async () => {
		const base = fixtureWith({ "uni:hat_cap": { hidden: true } });
		const secret = {
			...base.items.find((item) => item.id === "uni:mask_bandit")!,
			secret: { hint: "a masked stranger" }
		} as CatalogueItem;
		setCatalogueForTest({
			...base,
			items: base.items.map((item) => (item.id === secret.id ? secret : item))
		});
		render(ShopScreen);
		flushSync();
		await openSearch();

		// INFO: search by the shown names ("Bandit mask", "Cap"), not the ids.
		await search("Bandit");
		expect(searchResultIds()).not.toContain("uni:mask_bandit");
		expect(searchDialog().querySelector("[data-search-empty]")).toHaveTextContent("Bandit");

		await search("Cap");
		expect(searchResultIds()).not.toContain("uni:hat_cap");

		await search("scarf");
		expect(searchResultIds()).toEqual(["uni:body_scarf"]);
	});

	it("opens the item view for a picked item and closes the overlay", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		await openSearch();
		await search("scarf");

		await fireEvent.click(searchDialog().querySelector('[data-item-id="uni:body_scarf"]')!);

		expect(screen.queryByRole("dialog")).toBeNull();
		const view = itemView(container);
		await vi.waitFor(() => expect(document.activeElement).toBe(view.querySelector(".view-name")));
		await tick();
		expect(document.activeElement).toBe(view.querySelector(".view-name"));
	});

	it("opens a picked rule set over the Rules grid", async () => {
		setRuleCatalogueForTest({ official: [], items: [RULE_ITEM] });
		const { container } = render(ShopScreen);
		flushSync();
		await openSearch();
		await search("party");

		await fireEvent.click(searchDialog().querySelector(`[data-item-id="${RULE_ITEM.id}"]`)!);

		expect(screen.queryByRole("dialog")).toBeNull();
		const view = itemView(container);
		await vi.waitFor(() => expect(document.activeElement).toBe(view.querySelector(".view-name")));

		storeNavContext.current?.onBack();
		flushSync();
		expect(screen.getByRole("heading", { level: 2, name: "Rules" })).toBeInTheDocument();
		expect(cardIds(container)).toEqual([RULE_ITEM.id]);
		await vi.waitFor(() => expect(document.activeElement).toBe(cardFor(container, RULE_ITEM.id)));
	});

	it("opens an avatar item from a filtered grid with its preview-mode picker", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		setFeed("popular");

		await fireEvent.click(cardFor(container, "uni:hat_cap"));

		const group = within(itemView(container)).getByRole("radiogroup", { name: "Preview mode" });
		expect(group).toBeInTheDocument();
		expect(
			within(group)
				.getAllByRole("radio")
				.map((radio) => radio.textContent?.trim())
		).toEqual(["Isolated", "On me"]);
	});

	it("opens an avatar item from a search result with its preview-mode picker", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		await openSearch();
		await search("cap");

		await fireEvent.click(searchDialog().querySelector('[data-item-id="uni:hat_cap"]')!);

		const group = within(itemView(container)).getByRole("radiogroup", { name: "Preview mode" });
		expect(group).toBeInTheDocument();
		expect(within(group).getByRole("radio", { name: "On me" })).toBeInTheDocument();
	});

	it("keeps the Game and Art picker on a table cosmetic in a filtered grid", async () => {
		const base = fixture();
		setCatalogueForTest({ ...base, items: [...base.items, CARD_FACE] });
		const { container } = render(ShopScreen);
		flushSync();
		setFeed("popular");

		await fireEvent.click(cardFor(container, CARD_FACE.id));

		const group = within(itemView(container)).getByRole("radiogroup", { name: "Preview mode" });
		expect(
			within(group)
				.getAllByRole("radio")
				.map((radio) => radio.textContent?.trim())
		).toEqual(["Game", "Art"]);
		// INFO: without a runnable game preview the view still opens on the art.
		expect(within(group).getByRole("radio", { name: "Art" })).toHaveAttribute(
			"aria-checked",
			"true"
		);
		expect(itemView(container).querySelector(".item-stage")?.getAttribute("data-mode")).toBe(
			"poster"
		);
	});

	it("keeps one mode, so no picker, for a set in the Avatar grid", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		await fireEvent.click(typeTile(container, "avatar"));

		await fireEvent.click(cardFor(container, "uni:set_suit"));

		expect(within(itemView(container)).queryByRole("radiogroup")).toBeNull();
	});

	it("closes on Escape and leaves the feed as it was", async () => {
		const { container } = render(ShopScreen);
		flushSync();
		await openSearch();

		await fireEvent.keyDown(searchDialog(), { key: "Escape" });

		expect(screen.queryByRole("dialog")).toBeNull();
		expect(container.querySelector("[data-hero-id]")).toBeTruthy();
	});
});
