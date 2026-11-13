import { describe, it, expect, beforeEach, afterEach, vi } from "vitest";
import { isBuyableNow, isSwatchBuyable } from "$lib/shop/shopBackend";
import { ShopMock, shopMock } from "$lib/stores/shopMock.svelte";
import type { Catalogue, CatalogueItem, Palette } from "$lib/avatar/types";

const NOW = Date.parse("2026-10-19T12:00:00Z");

function makeItem(overrides: Partial<CatalogueItem> = {}): CatalogueItem {
	return {
		id: "uni:test",
		slot: "eyes",
		name: "Test",
		asset: { kind: "strip", path: "test.png" },
		regions: 1,
		rarity: "common",
		price: 100,
		...overrides
	};
}

function makeCatalogue(items: CatalogueItem[], palettes: Palette[] = []): Catalogue {
	return { version: 1, shape_sockets: {}, palettes, items, curation: { hero: [], rows: [] } };
}

describe("isBuyableNow", () => {
	it("is false for a starter item", () => {
		expect(isBuyableNow(makeItem({ starter: true }), NOW)).toBe(false);
	});

	it("is false for a hidden item", () => {
		expect(isBuyableNow(makeItem({ hidden: true }), NOW)).toBe(false);
	});

	it("is false for an unlisted item", () => {
		expect(isBuyableNow(makeItem({ unlisted: true }), NOW)).toBe(false);
	});

	it("is false before available_from", () => {
		expect(isBuyableNow(makeItem({ available_from: "2026-10-20T00:00:00Z" }), NOW)).toBe(false);
	});

	it("is false after available_until", () => {
		expect(isBuyableNow(makeItem({ available_until: "2026-10-18T00:00:00Z" }), NOW)).toBe(false);
	});

	it("is true inside the date window", () => {
		const item = makeItem({
			available_from: "2026-10-18T00:00:00Z",
			available_until: "2026-10-20T00:00:00Z"
		});
		expect(isBuyableNow(item, NOW)).toBe(true);
	});

	it("is true for a plain listed item", () => {
		expect(isBuyableNow(makeItem(), NOW)).toBe(true);
	});
});

describe("isSwatchBuyable", () => {
	const palette: Palette = { id: "uni:neon", name: "Neon", price: 250, swatches: [] };

	it("is true only for a priced swatch in a non-starter palette", () => {
		expect(isSwatchBuyable({ palette, swatch: { id: "a:b", hex: "#000000", price: 100 } })).toBe(
			true
		);
		expect(isSwatchBuyable({ palette, swatch: { id: "a:b", hex: "#000000" } })).toBe(false);
		expect(
			isSwatchBuyable({
				palette: { ...palette, starter: true },
				swatch: { id: "a:b", hex: "#000000", price: 100 }
			})
		).toBe(false);
		expect(
			isSwatchBuyable({
				palette,
				swatch: { id: "a:b", hex: "#000000", price: 100, hidden: true }
			})
		).toBe(false);
	});
});

describe("ShopMock", () => {
	const catalogue = makeCatalogue(
		[
			makeItem({ id: "uni:starter", slot: "shape", price: 0, starter: true }),
			makeItem({ id: "uni:exact", price: 1500 }),
			makeItem({ id: "uni:pricey", price: 2000 }),
			makeItem({ id: "uni:hidden", price: 100, hidden: true })
		],
		[
			{
				id: "basic",
				name: "Basic",
				price: 0,
				starter: true,
				swatches: [{ id: "basic:red", hex: "#e84a4a" }]
			},
			{
				id: "uni:neon",
				name: "Neon",
				price: 250,
				swatches: [
					{ id: "uni:neon:hot", hex: "#ff2d95", price: 250, rarity: "rare" },
					{ id: "uni:neon:secret", hex: "#00e5ff", price: 600, hidden: true },
					{ id: "uni:neon:free", hex: "#ffffff" }
				]
			}
		]
	);

	let mock: ShopMock;

	beforeEach(() => {
		mock = new ShopMock(catalogue);
	});

	it("starts with a balance of 1500", () => {
		expect(mock.balance).toBe(1500);
	});

	it("starts owning the starters only", () => {
		expect(mock.owned.has("uni:starter")).toBe(true);
		expect(mock.owned.has("uni:exact")).toBe(false);
	});

	it("starts owning the starter palettes by id, not by swatch", () => {
		expect(mock.owned.has("basic")).toBe(true);
		expect(mock.owned.has("basic:red")).toBe(false);
	});

	it("buys a paid swatch and owns its id", async () => {
		const result = await mock.buy("uni:neon:hot");
		expect(result).toEqual({ ok: true, balance: 1250 });
		expect(mock.owned.has("uni:neon:hot")).toBe(true);
	});

	it("gives already_owned for a starter swatch", async () => {
		const result = await mock.buy("basic:red");
		expect(result).toEqual({ ok: false, reason: "already_owned" });
	});

	it("gives not_available for a hidden or unpriced swatch", async () => {
		expect(await mock.buy("uni:neon:secret")).toEqual({ ok: false, reason: "not_available" });
		expect(await mock.buy("uni:neon:free")).toEqual({ ok: false, reason: "not_available" });
		expect(mock.balance).toBe(1500);
	});

	it("buys a palette id and records only that id, like the server", async () => {
		const result = await mock.buy("uni:neon");
		expect(result).toEqual({ ok: true, balance: 1250 });
		expect(mock.owned.has("uni:neon")).toBe(true);
		expect(mock.owned.has("uni:neon:hot")).toBe(false);
		expect(mock.owned.has("uni:neon:secret")).toBe(false);
	});

	it("gives already_owned buying a palette twice or a starter palette", async () => {
		await mock.buy("uni:neon");
		expect(await mock.buy("uni:neon")).toEqual({ ok: false, reason: "already_owned" });
		expect(await mock.buy("basic")).toEqual({ ok: false, reason: "already_owned" });
	});

	it("gives insufficient_cash for a palette the account cannot afford", async () => {
		const poor = new ShopMock(catalogue, { balance: 100 });
		expect(await poor.buy("uni:neon")).toEqual({ ok: false, reason: "insufficient_cash" });
		expect(poor.balance).toBe(100);
		expect(poor.owned.has("uni:neon")).toBe(false);
	});

	it("gives already_owned for a swatch of an owned palette", async () => {
		await mock.buy("uni:neon");
		expect(await mock.buy("uni:neon:hot")).toEqual({ ok: false, reason: "already_owned" });
	});

	it("buying exactly at the price leaves a balance of 0", async () => {
		const result = await mock.buy("uni:exact");
		expect(result).toEqual({ ok: true, balance: 0 });
		expect(mock.balance).toBe(0);
	});

	it("one short gives insufficient_cash and changes nothing", async () => {
		const result = await mock.buy("uni:pricey");
		expect(result).toEqual({ ok: false, reason: "insufficient_cash" });
		expect(mock.balance).toBe(1500);
		expect(mock.owned.has("uni:pricey")).toBe(false);
	});

	it("a second buy of an owned item gives already_owned", async () => {
		await mock.buy("uni:exact");
		const result = await mock.buy("uni:exact");
		expect(result).toEqual({ ok: false, reason: "already_owned" });
		expect(mock.balance).toBe(0);
	});

	it("gives already_owned for a starter", async () => {
		const result = await mock.buy("uni:starter");
		expect(result).toEqual({ ok: false, reason: "already_owned" });
	});

	it("gives unknown_item for an id the catalogue does not list", async () => {
		const result = await mock.buy("uni:nope");
		expect(result).toEqual({ ok: false, reason: "unknown_item" });
	});

	it("gives not_available for a hidden item", async () => {
		const result = await mock.buy("uni:hidden");
		expect(result).toEqual({ ok: false, reason: "not_available" });
		expect(mock.balance).toBe(1500);
	});

	it("gives guest for a guest account", async () => {
		const guest = new ShopMock(catalogue, { guest: true });
		const result = await guest.buy("uni:exact");
		expect(result).toEqual({ ok: false, reason: "guest" });
		expect(guest.balance).toBe(1500);
	});

	it("deducts once for two rapid buys of the same item", async () => {
		const results = await Promise.all([mock.buy("uni:exact"), mock.buy("uni:exact")]);
		expect(mock.balance).toBe(0);
		expect(results.filter((result) => result.ok)).toHaveLength(1);
	});

	it("toggles an item on and off the wishlist", async () => {
		expect(await mock.toggleWishlist("uni:exact")).toEqual({
			ok: true,
			items: ["uni:exact"]
		});
		expect(await mock.wishlist()).toEqual({ ok: true, items: ["uni:exact"] });

		expect(await mock.toggleWishlist("uni:exact")).toEqual({ ok: true, items: [] });
	});

	it("rejects unknown and hidden items from the wishlist", async () => {
		expect(await mock.toggleWishlist("uni:nope")).toEqual({
			ok: false,
			code: "unknown_item"
		});
		expect(await mock.toggleWishlist("uni:hidden")).toEqual({
			ok: false,
			code: "not_available"
		});
	});

	it("lists popular catalogue items with wishlist counts", async () => {
		await mock.toggleWishlist("uni:exact");

		const result = await mock.popular(30);

		expect(result.ok).toBe(true);
		if (!result.ok) return;
		const row = result.items.find((entry) => entry.item === "uni:exact");
		expect(row).toEqual({ item: "uni:exact", purchases: 0, wishlists: 1 });
		expect(result.items.some((entry) => entry.item === "uni:hidden")).toBe(false);
	});

	it("gives a guest code guest and an empty wishlist", async () => {
		const guest = new ShopMock(catalogue, { guest: true });

		expect(await guest.toggleWishlist("uni:exact")).toEqual({
			ok: false,
			code: "guest"
		});
		expect(await guest.wishlist()).toEqual({ ok: false, code: "guest" });
	});

	it("starts with every cosmetic slot empty", async () => {
		expect(await mock.cosmetics()).toEqual({
			ok: true,
			slots: { card_face: null, card_back: null, playmat: null, background: null }
		});
	});

	it("equips a cosmetic slot and returns the new slots", async () => {
		const result = await mock.equipCosmetic("card_back", "uni:back_neon");

		expect(result).toEqual({
			ok: true,
			slots: { card_face: null, card_back: "uni:back_neon", playmat: null, background: null }
		});
		expect(await mock.cosmetics()).toEqual(result);
	});

	it("clears a cosmetic slot back to the default look", async () => {
		await mock.equipCosmetic("card_back", "uni:back_neon");

		const result = await mock.equipCosmetic("card_back", null);

		expect(result).toMatchObject({ ok: true, slots: { card_back: null } });
	});

	it("equips the background slot", async () => {
		const result = await mock.equipCosmetic("background", "uni:backdrop_midnight");

		expect(result).toMatchObject({ ok: true, slots: { background: "uni:backdrop_midnight" } });
	});

	it("gives a guest code guest and keeps the slots empty", async () => {
		const guest = new ShopMock(catalogue, { guest: true });

		expect(await guest.cosmetics()).toEqual({ ok: false, code: "guest" });
		expect(await guest.equipCosmetic("playmat", "uni:mat_felt")).toEqual({
			ok: false,
			code: "guest"
		});
	});
});

describe("shopMock singleton", () => {
	it("is a ShopMock with the launch balance and starters owned", () => {
		expect(shopMock).toBeInstanceOf(ShopMock);
		expect(shopMock.balance).toBe(1500);
		expect(shopMock.owned.has("uni:round")).toBe(true);
		expect(shopMock.owned.has("uni:eyes_dot")).toBe(true);
	});
});

describe("ShopMock sale and secret", () => {
	const saleNow = Date.parse("2026-10-19T12:00:00Z");
	const dayMs = 24 * 60 * 60 * 1000;
	const catalogue = makeCatalogue([
		makeItem({
			id: "uni:on_sale",
			price: 1000,
			sale: {
				price: 600,
				from: new Date(saleNow - dayMs).toISOString(),
				until: new Date(saleNow + dayMs).toISOString()
			}
		}),
		makeItem({
			id: "uni:sale_over",
			price: 1000,
			sale: {
				price: 600,
				from: new Date(saleNow - 2 * dayMs).toISOString(),
				until: new Date(saleNow - dayMs).toISOString()
			}
		}),
		makeItem({ id: "uni:hush", price: 100, secret: { hint: "find it" } })
	]);

	beforeEach(() => {
		vi.useFakeTimers();
		vi.setSystemTime(saleNow);
	});

	afterEach(() => {
		vi.useRealTimers();
	});

	it("debits the sale price inside the window", async () => {
		const mock = new ShopMock(catalogue);
		expect(await mock.buy("uni:on_sale")).toEqual({ ok: true, balance: 900 });
	});

	it("checks the balance against the sale price", async () => {
		const mock = new ShopMock(catalogue, { balance: 700 });
		expect(await mock.buy("uni:on_sale")).toEqual({ ok: true, balance: 100 });
	});

	it("debits the list price outside the window", async () => {
		const mock = new ShopMock(catalogue);
		expect(await mock.buy("uni:sale_over")).toEqual({ ok: true, balance: 500 });
	});

	it("refuses a secret item with not_available and keeps the balance", async () => {
		const mock = new ShopMock(catalogue);
		expect(await mock.buy("uni:hush")).toEqual({ ok: false, reason: "not_available" });
		expect(mock.balance).toBe(1500);
		expect(mock.owned.has("uni:hush")).toBe(false);
	});
});
