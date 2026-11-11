/**
 * @file shopBackend.ts
 * @brief The economy interface the Shop screen talks to, plus its helpers.
 * Today the mock store implements it; the real client can replace it later.
 */

import { isAvailable } from "$lib/avatar/catalogue";
import type { CatalogueItem, CosmeticSlot, Palette, Swatch } from "$lib/avatar/types";

/** Why a purchase failed. `network` means the request never produced a usable answer. */
export type BuyFailure =
	| "insufficient_cash"
	| "already_owned"
	| "not_available"
	| "unknown_item"
	| "guest"
	| "price_changed"
	| "network";

/** The outcome of a purchase: the new balance, or a reason it did not happen. */
export type BuyResult =
	| { ok: true; balance: number }
	| { ok: false; reason: Exclude<BuyFailure, "price_changed"> }
	| { ok: false; reason: "price_changed"; price: number };

/** One row of the 7-day popular shelf. */
export interface PopularItem {
	item: string;
	purchases: number;
	wishlists: number;
}

/** The account's wishlist, or the server's error code. */
export type WishlistResult = { ok: true; items: string[] } | { ok: false; code: string };

/** The cosmetic slots an account can equip, one item id each. */
export type CosmeticSlots = Record<CosmeticSlot, string | null>;

export type { CosmeticSlot };

/** The account's equipped cosmetic slots, or the server's error code. */
export type CosmeticsResult = { ok: true; slots: CosmeticSlots } | { ok: false; code: string };

/** The popular shelf rows, or the server's error code. */
export type PopularResult = { ok: true; items: PopularItem[] } | { ok: false; code: string };

/** One enabled Blanks provider as `GET /economy/blanks` lists it. */
export interface BlanksProviderState {
	id: string;
	reward: number;
	cooldown_s: number;
	daily_cap: number;
	claims_today: number;
	/** Unix seconds when the next claim is allowed. */
	next_at: number;
	/** Unix seconds when the daily count resets. */
	resets_at: number;
}

/** The enabled providers and the server clock, or the server's error code. */
export type BlanksStatusResult =
	{ ok: true; providers: BlanksProviderState[]; now: number } | { ok: false; code: string };

/** Why a Blanks claim failed. `network` means no usable answer came back. */
export type BlanksClaimFailure =
	| "guest"
	| "provider_disabled"
	| "unverified"
	| "unknown_provider"
	| "cooldown"
	| "daily_cap"
	| "network";

/** The outcome of a claim: the new balance and reward, or why nothing was granted. */
export type BlanksClaimResult =
	| { ok: true; balance: number; reward: number }
	| { ok: false; reason: BlanksClaimFailure; retryAt?: number };

/** What the Shop screen needs from an economy backend. */
export interface ShopBackend {
	readonly balance: number;
	readonly owned: ReadonlySet<string>;
	/**
	 * Buys the item. `expectedPrice` is the price the player saw; a server whose
	 * price differs refuses with `price_changed` and charges nothing.
	 */
	buy(itemId: string, expectedPrice?: number): Promise<BuyResult>;
	/** Reads the account's wishlist. Absent on backends without one. */
	wishlist?(): Promise<WishlistResult>;
	/** Adds the item when missing, removes it otherwise. */
	toggleWishlist?(itemId: string): Promise<WishlistResult>;
	/** Reads the most-bought items over `days`. */
	popular?(days?: number): Promise<PopularResult>;
	/** Reads the account's equipped cosmetics. Absent on backends without them. */
	cosmetics?(): Promise<CosmeticsResult>;
	/** Equips `item` in `slot`, or clears it for a null `item`; returns the new slots. */
	equipCosmetic?(slot: CosmeticSlot, item: string | null): Promise<CosmeticsResult>;
	/** Lists the enabled Blanks providers. Absent on backends without them. */
	blanksStatus?(): Promise<BlanksStatusResult>;
	/** Claims the provider's reward; `proof` is what its verifier checks. */
	claimBlanks?(provider: string, proof?: string): Promise<BlanksClaimResult>;
}

/**
 * Whether the shop lists the item as buyable at `nowMs`: it is not a starter,
 * not hidden, not unlisted, and inside its availability window.
 */
export function isBuyableNow(item: CatalogueItem, nowMs: number): boolean {
	if (item.starter === true || item.hidden) return false;
	return isAvailable(item, new Date(nowMs));
}

/** A swatch with the palette that holds it. */
export interface SwatchEntry {
	swatch: Swatch;
	palette: Palette;
}

/**
 * Whether the shop sells the swatch alone now: the palette is not a starter
 * palette, the swatch is not hidden or unlisted, and it has a price.
 */
export function isSwatchBuyable(entry: SwatchEntry): boolean {
	if (entry.palette.starter === true) return false;
	if (entry.swatch.hidden === true || entry.swatch.unlisted === true) return false;
	return entry.swatch.price !== undefined;
}
