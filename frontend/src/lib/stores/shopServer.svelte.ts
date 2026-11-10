/**
 * @file shopServer.svelte.ts
 * @brief The server-backed economy the Shop screen talks to.
 * Reads the account's balance, ownership and ledger from `/economy/me` and
 * buys through `/shop/buy`, validating every payload before trusting it.
 */

import { z } from "zod";
import type {
	BuyFailure,
	BuyResult,
	CosmeticSlot,
	CosmeticsResult,
	PopularItem,
	PopularResult,
	ShopBackend,
	WishlistResult
} from "$lib/shop/shopBackend";
import type { SessionStore } from "$stores/sessionStore";

/** Lifecycle of the account economy: nothing fetched, in flight, loaded, failed. */
export type ShopStatus = "idle" | "loading" | "ready" | "error";

/** One row of the account's cash ledger, newest first as the server sends it. */
export interface LedgerRow {
	amount: number;
	source: string;
	ref: string;
	created_at: number;
}

/** Wire shape of `GET /economy/me`. Loose, so the server may add fields. */
const EconomyMeSchema = z.looseObject({
	balance: z.number().int().nonnegative(),
	owned: z.array(z.string()),
	ledger: z.array(
		z.looseObject({
			amount: z.number().int(),
			source: z.string(),
			ref: z.string(),
			created_at: z.number().int()
		})
	)
});

/** Wire shape of a successful `POST /shop/buy`. */
const BuyResponseSchema = z.looseObject({
	balance: z.number().int().nonnegative(),
	item: z.string()
});

/** Wire shape of `GET/POST/DELETE /shop/wishlist`. */
const WishlistSchema = z.looseObject({
	items: z.array(z.string())
});

/** Wire shape of `GET /shop/popular`. */
const PopularSchema = z.looseObject({
	days: z.number().int().positive(),
	items: z.array(
		z.looseObject({
			item: z.string(),
			purchases: z.number().int().nonnegative(),
			wishlists: z.number().int().nonnegative()
		})
	)
});

/** Wire shape of `GET/PUT /cosmetics/me`. */
const CosmeticsSchema = z.looseObject({
	slots: z.looseObject({
		card_face: z.string().nullable(),
		card_back: z.string().nullable(),
		playmat: z.string().nullable(),
		// INFO: optional so a server from before the background slot still parses.
		background: z
			.string()
			.nullable()
			.optional()
			.transform((value) => value ?? null)
	})
});

/** Wire shape of a rejected request's `{ error }` body. */
const ErrorSchema = z.looseObject({ error: z.string() });

/** Wire shape of a `409 price_changed` answer: the price now in force. */
const PriceChangedSchema = z.looseObject({
	error: z.literal("price_changed"),
	price: z.number().int().nonnegative()
});

/** The economy endpoints, relative to the app origin. */
const ECONOMY_ME_URL = "/economy/me";
const BUY_URL = "/shop/buy";
const WISHLIST_URL = "/shop/wishlist";
const POPULAR_URL = "/shop/popular";
const COSMETICS_URL = "/cosmetics/me";

/** The failure reason each rejected purchase status stands for. */
const BUY_FAILURE_BY_STATUS: Readonly<Record<number, Exclude<BuyFailure, "price_changed">>> = {
	402: "insufficient_cash",
	409: "already_owned",
	410: "not_available",
	404: "unknown_item",
	403: "guest"
};

/**
 * @class ShopServer
 * @brief Holds the account's balance and ownership, synced with the server.
 *
 * A buy keeps its request id until the server gives a definite answer, so a
 * retry after a network failure reuses the same id and the server's idempotent
 * purchase cannot charge twice. Two calls for the same item while one is in
 * flight share that request.
 */
export class ShopServer implements ShopBackend, SessionStore {
	/** The account's cash balance, 0 until the first successful fetch. */
	balance = $state(0);

	/** Where the account economy currently is in its request lifecycle. */
	status = $state<ShopStatus>("idle");

	/** True when `/economy/me` rejected the session, so the screen can send the user to log in. */
	needsLogin = $state(false);

	/** The account's recent ledger rows, newest first. */
	ledger = $state<readonly LedgerRow[]>([]);

	#owned = $state<Set<string>>(new Set());

	/** The wishlist as the server last sent it, so a toggle knows which verb to use. */
	#wishlist = new Set<string>();

	/** Buys currently in flight, keyed by item id. */
	#inFlight = new Map<string, Promise<BuyResult>>();

	/** The request id a retry of the last click must reuse, keyed by item id. */
	#requestIds = new Map<string, string>();

	/** The ids the account owns, starters included. */
	get owned(): ReadonlySet<string> {
		return this.#owned;
	}

	/**
	 * @brief Clears the previous account's economy when the session ends.
	 * Pending buys and their request ids are dropped too: the next session
	 * must not inherit another account's purchase.
	 */
	reset(): void {
		this.balance = 0;
		this.#owned = new Set();
		this.ledger = [];
		this.status = "idle";
		this.needsLogin = false;
		this.#wishlist = new Set();
		this.#inFlight.clear();
		this.#requestIds.clear();
	}

	/**
	 * @brief Fetches the account's balance, ownership and ledger.
	 * A 401 marks the session as expired (`needsLogin`); a 403 is a guest, who
	 * has no account economy and reads as an empty balance. Any other failure,
	 * including a malformed body, leaves the previous state and sets `error`.
	 */
	async fetchMine(): Promise<void> {
		this.status = "loading";
		this.needsLogin = false;
		try {
			const res = await fetch(ECONOMY_ME_URL, {
				credentials: "include",
				headers: { "Content-Type": "application/json" }
			});

			if (res.status === 401) {
				this.status = "error";
				this.needsLogin = true;
				return;
			}

			if (res.status === 403) {
				this.balance = 0;
				this.#owned = new Set();
				this.ledger = [];
				this.status = "ready";
				return;
			}

			if (!res.ok) {
				this.status = "error";
				return;
			}

			const data = await res.json().catch(() => null);
			const parsed = EconomyMeSchema.safeParse(data);
			if (!parsed.success) {
				this.status = "error";
				return;
			}

			this.balance = parsed.data.balance;
			this.#owned = new Set(parsed.data.owned);
			this.ledger = parsed.data.ledger;
			this.status = "ready";
		} catch {
			this.status = "error";
		}
	}

	/**
	 * @brief Attempts to buy an item through the server.
	 * Sends one request per item while a buy is in flight; a retry after a
	 * network failure reuses the request id of the click it belongs to.
	 * @param itemId The catalogue id to buy.
	 * @param expectedPrice The price the player saw; the server refuses a different one.
	 */
	buy(itemId: string, expectedPrice?: number): Promise<BuyResult> {
		const inFlight = this.#inFlight.get(itemId);
		if (inFlight) return inFlight;

		const requestId = this.#requestIds.get(itemId) ?? crypto.randomUUID();
		this.#requestIds.set(itemId, requestId);

		const pending = this.#sendBuy(itemId, requestId, expectedPrice).finally(() => {
			this.#inFlight.delete(itemId);
		});
		this.#inFlight.set(itemId, pending);
		return pending;
	}

	/** @brief Reads the account's wishlist. */
	wishlist(): Promise<WishlistResult> {
		return this.#sendWishlist("GET");
	}

	/**
	 * @brief Adds the item when the server's copy lacks it, removes it otherwise.
	 * The verb follows the last list the server sent.
	 * @param itemId The catalogue id to toggle.
	 */
	toggleWishlist(itemId: string): Promise<WishlistResult> {
		const method = this.#wishlist.has(itemId) ? "DELETE" : "POST";
		return this.#sendWishlist(method, itemId);
	}

	/**
	 * @brief Reads the popular shelf over `days`.
	 * @param days The lookback window, seven days by default.
	 */
	async popular(days = 7): Promise<PopularResult> {
		try {
			const res = await fetch(`${POPULAR_URL}?days=${days}`, {
				credentials: "include",
				headers: { "Content-Type": "application/json" }
			});

			if (!res.ok) return { ok: false, code: await this.#errorCode(res) };

			const data = await res.json().catch(() => null);
			const parsed = PopularSchema.safeParse(data);
			if (!parsed.success) return { ok: false, code: "network" };

			const items: PopularItem[] = parsed.data.items;
			return { ok: true, items };
		} catch {
			return { ok: false, code: "network" };
		}
	}

	/**
	 * @brief Reads the account's equipped cosmetic slots.
	 */
	cosmetics(): Promise<CosmeticsResult> {
		return this.#sendCosmetics("GET");
	}

	/**
	 * @brief Equips `item` in `slot` over `PUT /cosmetics/me`.
	 * @param slot The slot to equip into.
	 * @param item The owned cosmetic's id.
	 */
	equipCosmetic(slot: CosmeticSlot, item: string): Promise<CosmeticsResult> {
		return this.#sendCosmetics("PUT", { slot, item });
	}

	/**
	 * @brief Sends one cosmetics request and returns the slots the server sent.
	 * A malformed 200 body is treated like a network failure.
	 */
	async #sendCosmetics(
		method: string,
		body?: { slot: CosmeticSlot; item: string }
	): Promise<CosmeticsResult> {
		try {
			const res = await fetch(COSMETICS_URL, {
				method,
				credentials: "include",
				headers: { "Content-Type": "application/json" },
				body: body === undefined ? undefined : JSON.stringify(body)
			});

			if (!res.ok) return { ok: false, code: await this.#errorCode(res) };

			const data = await res.json().catch(() => null);
			const parsed = CosmeticsSchema.safeParse(data);
			if (!parsed.success) return { ok: false, code: "network" };

			return { ok: true, slots: parsed.data.slots };
		} catch {
			return { ok: false, code: "network" };
		}
	}

	/**
	 * @brief Sends one wishlist request and mirrors a good answer locally.
	 * A malformed 200 body is treated like a network failure.
	 */
	async #sendWishlist(method: string, itemId?: string): Promise<WishlistResult> {
		try {
			const res = await fetch(WISHLIST_URL, {
				method,
				credentials: "include",
				headers: { "Content-Type": "application/json" },
				body: itemId === undefined ? undefined : JSON.stringify({ item: itemId })
			});

			if (!res.ok) return { ok: false, code: await this.#errorCode(res) };

			const data = await res.json().catch(() => null);
			const parsed = WishlistSchema.safeParse(data);
			if (!parsed.success) return { ok: false, code: "network" };

			this.#wishlist = new Set(parsed.data.items);
			return { ok: true, items: parsed.data.items };
		} catch {
			return { ok: false, code: "network" };
		}
	}

	/** @brief The server's error code, or `network` when the body is not one. */
	async #errorCode(res: Response): Promise<string> {
		const data = await res.json().catch(() => null);
		const parsed = ErrorSchema.safeParse(data);
		return parsed.success ? parsed.data.error : "network";
	}

	/**
	 * @brief Performs one purchase request and folds a good answer into state.
	 * A malformed 200 body is treated like a network failure: nothing is
	 * trusted and the request id stays for the retry.
	 */
	async #sendBuy(itemId: string, requestId: string, expectedPrice?: number): Promise<BuyResult> {
		try {
			const res = await fetch(BUY_URL, {
				method: "POST",
				credentials: "include",
				headers: { "Content-Type": "application/json" },
				body: JSON.stringify({
					item: itemId,
					request_id: requestId,
					...(expectedPrice === undefined ? {} : { expected_price: expectedPrice })
				})
			});

			if (res.ok) {
				const data = await res.json().catch(() => null);
				const parsed = BuyResponseSchema.safeParse(data);
				if (!parsed.success || parsed.data.item !== itemId) {
					return { ok: false, reason: "network" };
				}

				this.#requestIds.delete(itemId);
				this.balance = parsed.data.balance;
				this.#owned.add(parsed.data.item);
				return { ok: true, balance: parsed.data.balance };
			}

			if (res.status === 409) {
				const changed = PriceChangedSchema.safeParse(await res.json().catch(() => null));
				if (changed.success) {
					this.#requestIds.delete(itemId);
					return { ok: false, reason: "price_changed", price: changed.data.price };
				}
			}

			const failure = BUY_FAILURE_BY_STATUS[res.status];
			if (failure !== undefined) {
				this.#requestIds.delete(itemId);
				return { ok: false, reason: failure };
			}

			if (res.status === 401) {
				this.#requestIds.delete(itemId);
				this.status = "error";
				this.needsLogin = true;
			}
			return { ok: false, reason: "network" };
		} catch {
			return { ok: false, reason: "network" };
		}
	}
}

/** Singleton instance exported for use by the Svelte components. */
export const shopServer = new ShopServer();
