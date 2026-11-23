import { describe, it, expect, beforeEach, vi } from "vitest";

const STORAGE_KEY = "uni:shop-space-tab";

async function loadStore() {
	vi.resetModules();
	return import("$stores/shopSpace.svelte");
}

describe("storeShopSpace", () => {
	beforeEach(() => {
		localStorage.clear();
	});

	it("restores a stored collection tab", async () => {
		localStorage.setItem(STORAGE_KEY, "collection");
		const { storeShopSpace } = await loadStore();
		expect(storeShopSpace.lastTab).toBe("collection");
	});

	it("restores a stored decks tab", async () => {
		localStorage.setItem(STORAGE_KEY, "decks");
		const { storeShopSpace } = await loadStore();
		expect(storeShopSpace.lastTab).toBe("decks");
	});

	it("falls back to shop for an invalid stored value", async () => {
		localStorage.setItem(STORAGE_KEY, "garbage");
		const { storeShopSpace } = await loadStore();
		expect(storeShopSpace.lastTab).toBe("shop");
	});

	it("defaults to shop without a stored value", async () => {
		const { storeShopSpace } = await loadStore();
		expect(storeShopSpace.lastTab).toBe("shop");
	});

	it("defaults feed to home and section to avatar", async () => {
		const { storeShopSpace } = await loadStore();
		expect(storeShopSpace.feed).toBe("home");
		expect(storeShopSpace.section).toBe("avatar");
	});

	it("remember sets lastTab and persists it", async () => {
		const { storeShopSpace, SHOP_SPACE_STORAGE_KEY } = await loadStore();
		storeShopSpace.remember("collection");
		expect(storeShopSpace.lastTab).toBe("collection");
		expect(SHOP_SPACE_STORAGE_KEY).toBe(STORAGE_KEY);
		expect(localStorage.getItem(STORAGE_KEY)).toBe("collection");
	});
});
