/**
 * @file shopSpace.svelte.ts
 * @brief Shared state for the shop space, whose three tabs are the Shop, My
 * Collection and Workshop screens. Remembers the tab used last so the primary
 * nav's Shop entry reopens it, and holds the current shop feed and collection
 * section.
 */

export type ShopSpaceTab = "shop" | "collection" | "workshop" | "decks";
export type ShopFeed = "home" | "new" | "popular" | "sale" | "cheapest" | "wishlist";
export type CollectionSection =
	"avatar" | "cards" | "board" | "rules" | "background" | "palettes" | "fx";

export const SHOP_SPACE_STORAGE_KEY = "uni:shop-space-tab";

const SHOP_SPACE_TABS: readonly ShopSpaceTab[] = ["shop", "collection", "workshop", "decks"];

function isShopSpaceTab(value: string | null): value is ShopSpaceTab {
	return SHOP_SPACE_TABS.includes(value as ShopSpaceTab);
}

function readStoredTab(): ShopSpaceTab {
	if (typeof localStorage === "undefined") return "shop";
	const stored = localStorage.getItem(SHOP_SPACE_STORAGE_KEY);
	return isShopSpaceTab(stored) ? stored : "shop";
}

class StoreShopSpace {
	lastTab = $state<ShopSpaceTab>(readStoredTab());
	feed = $state<ShopFeed>("home");
	section = $state<CollectionSection>("avatar");

	remember(tab: ShopSpaceTab): void {
		this.lastTab = tab;
		if (typeof localStorage !== "undefined") localStorage.setItem(SHOP_SPACE_STORAGE_KEY, tab);
	}
}

export const storeShopSpace = new StoreShopSpace();
