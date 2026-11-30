/**
 * @file decksStore.svelte.ts
 * @brief The Decks screens' server-backed state. The server owns visibility,
 * slots, prices, availability and copy rights; the client renders its answers
 * and never guesses at a deck it cannot see.
 */

import { z } from "zod";
import type { SessionStore } from "$stores/sessionStore";

/** Per-deck visibility the server accepts. */
export type DeckVisibility = "private" | "friends" | "public";

/** The browse tab a deck page belongs to. */
export type DeckScope = "own" | "friends" | "public";

/** Filters and page of one `GET /decks` request; every field is optional. */
export interface DeckListQuery {
	scope?: DeckScope;
	query?: string;
	visibility?: DeckVisibility;
	limit?: number;
	offset?: number;
}

/** Lifecycle of the browse list. */
export type DeckListStatus =
	"idle" | "loading" | "ready" | "error" | "unavailable" | "unauthorized" | "guest";

/** Lifecycle of the slot counter. */
export type DeckSlotsStatus = "idle" | "loading" | "ready" | "error" | "unavailable" | "guest";

/** Which required mods this account cannot supply. */
export interface DeckAvailability {
	ok: boolean;
	missing_mods: string[];
}

/** Card and deck-setting overrides stored with a deck. */
export interface DeckOverrides {
	cards: Record<string, number>;
	settings: Record<string, unknown>;
}

/** One deck row as every deck route returns it. */
export interface DeckRow {
	deck_id: number;
	name: string;
	description: string;
	visibility: DeckVisibility;
	base_deck: string;
	mods: string[];
	overrides: DeckOverrides;
	copy_of: number | null;
	shared: boolean;
	owned: boolean;
	owner: string;
	availability: DeckAvailability;
	created_s: number;
	updated_s: number;
}

/** One settable value declared by the mods a base deck needs. */
export interface DeckBaseSetting {
	key: string;
	mod: string;
	label: string;
	unit: string;
	step: number;
	default: number;
	min?: number;
	max?: number;
	/** Text key of the help text; absent when the mod ships none. */
	description?: string;
}

/**
 * A mod-provided base deck from `GET /api/decks`. `cards` and `settings` are
 * optional on the wire: an older server sends only the setting declarations.
 */
export interface DeckBaseDeck {
	id: string;
	name: string;
	namespace: string;
	mods: string[];
	cards: Record<string, number>;
	settings: Record<string, number>;
	valid: boolean;
	setting_decls: DeckBaseSetting[];
}

/** One row of `GET /api/mods`, reduced to what the editor needs. */
export interface DeckModRow {
	id: string;
	folder: string;
	ok: boolean;
}

/** The exact body `POST /decks` and `PUT /decks/:id` accept. */
export interface DeckPayload {
	name: string;
	description: string;
	visibility: DeckVisibility;
	base_deck: string;
	mods: string[];
	overrides: { cards: Record<string, number>; settings: Record<string, number> };
}

/** The caller's slot accounting, price included. */
export interface DeckSlots {
	used: number;
	available: number;
	slots: number;
	max_slots: number;
	/** Null once every slot is unlocked; the server owns this price. */
	next_price: number | null;
	/** The server's total card limit; null when an older server omits it. */
	card_limit: number | null;
}

/** A minted or existing share code. */
export interface DeckShare {
	deck_id: number;
	share_code: string;
	shared: boolean;
}

/** Why a request failed, in terms the screens can translate. */
export type DeckFailureCode =
	| "bad_json"
	| "invalid_input"
	| "unauthorised"
	| "guest"
	| "forbidden"
	| "missing_mods"
	| "not_found"
	| "slots_full"
	| "insufficient_cash"
	| "rate_limited"
	| "unavailable"
	| "server"
	| "network";

/** A failed deck request. `detail` is the server's own explanation. */
export interface DeckFailure {
	ok: false;
	code: DeckFailureCode;
	detail: string;
	status?: number;
	/** The mods the server named on a 403 missing_mods answer. */
	missing_mods?: string[];
	/** Seconds from the server's Retry-After header on a 429. */
	retry_after_s?: number;
}

/** A deck request's outcome. */
export type DeckResult<T> = { ok: true; data: T } | DeckFailure;

const VisibilitySchema = z.enum(["private", "friends", "public"]);

const OverridesSchema = z.looseObject({
	cards: z.record(z.string(), z.number().int()).default({}),
	settings: z.record(z.string(), z.unknown()).default({})
});

/** Wire shape of one deck. Loose, so the server may add fields. */
const DeckSchema = z.looseObject({
	deck_id: z.number().int().positive(),
	name: z.string(),
	description: z.string(),
	visibility: VisibilitySchema,
	base_deck: z.string(),
	mods: z.array(z.string()),
	overrides: OverridesSchema,
	copy_of: z.number().int().positive().nullable(),
	shared: z.boolean(),
	owned: z.boolean(),
	owner: z.string(),
	availability: z.looseObject({
		ok: z.boolean(),
		missing_mods: z.array(z.string())
	}),
	created_s: z.number().int().nonnegative(),
	updated_s: z.number().int().nonnegative()
});

// INFO: an older server sends no total; the page itself is then the whole list.
const DeckListSchema = z.looseObject({
	decks: z.array(DeckSchema),
	total: z.number().int().nonnegative().optional()
});
const DeckEnvelopeSchema = z.looseObject({ deck: DeckSchema });

/** Wire shape of one declared base-deck setting. */
const BaseSettingSchema = z.looseObject({
	key: z.string(),
	mod: z.string().default(""),
	label: z.string().default(""),
	unit: z.string().default(""),
	step: z.number().int().default(1),
	default: z.number().int().default(0),
	min: z.number().int().optional(),
	max: z.number().int().optional(),
	description: z.string().optional()
});

/** Wire shape of one base deck. Counts and settings may be absent. */
const BaseDeckSchema = z.looseObject({
	id: z.string(),
	name: z.string(),
	namespace: z.string(),
	mods: z.array(z.string()).default([]),
	cards: z.record(z.string(), z.number().int().nonnegative()).default({}),
	settings: z.record(z.string(), z.number()).default({}),
	valid: z.boolean().default(true),
	setting_decls: z.array(BaseSettingSchema).default([])
});

const BaseDeckListSchema = z.looseObject({ decks: z.array(BaseDeckSchema) });

const ModCatalogSchema = z.looseObject({
	mods: z.array(
		z.looseObject({
			id: z.string(),
			folder: z.string().default(""),
			ok: z.boolean().default(true)
		})
	)
});

const SlotsSchema = z.looseObject({
	used: z.number().int().nonnegative(),
	available: z.number().int().nonnegative(),
	slots: z.number().int().nonnegative(),
	max_slots: z.number().int().nonnegative(),
	next_price: z.number().int().nonnegative().nullable(),
	// INFO: an older server omits the card limit; null means "show no limit".
	card_limit: z.number().int().positive().nullable().default(null)
});

const ShareSchema = z.looseObject({
	deck_id: z.number().int().positive(),
	share_code: z.string(),
	shared: z.boolean()
});

const DeletedSchema = z.looseObject({
	deck_id: z.number().int().positive(),
	deleted: z.literal(true)
});

const RevokedSchema = z.looseObject({
	deck_id: z.number().int().positive(),
	shared: z.literal(false)
});

/** The unpacked unlock answer; the slots route that follows is authoritative. */
const UnlockSchema = z.looseObject({});

const DECKS_URL = "/decks";
const BASE_DECKS_URL = "/api/decks";
const MOD_CATALOG_URL = "/api/mods";
const LIST_LIMIT = 100;
const MAX_REQUEST_ID_BYTES = 128;

/** The error codes the server sends, mapped to their client meaning. */
const FAILURE_CODES = new Set<string>([
	"bad_json",
	"invalid_input",
	"slots_full",
	"insufficient_cash",
	"missing_mods",
	"forbidden",
	"guest",
	"unauthorised",
	"rate_limited",
	"not_found"
]);

/** A fresh idempotency key for one unlock attempt. */
export function newDeckRequestId(): string {
	const id = crypto.randomUUID();
	return id.length > MAX_REQUEST_ID_BYTES ? id.slice(0, MAX_REQUEST_ID_BYTES) : id;
}

/** The error body the server writes for a refused request. */
function readErrorBody(text: string): {
	code: string;
	detail: string;
	missing_mods: string[];
} | null {
	if (text.trim() === "") return null;
	try {
		const body = JSON.parse(text) as {
			error?: unknown;
			detail?: unknown;
			missing_mods?: unknown;
		};
		return {
			code: typeof body.error === "string" ? body.error : "",
			detail: typeof body.detail === "string" ? body.detail : "",
			missing_mods: Array.isArray(body.missing_mods)
				? body.missing_mods.filter((id): id is string => typeof id === "string")
				: []
		};
	} catch {
		return null;
	}
}

/** Seconds from a Retry-After header, when the server sent a plain number. */
function readRetryAfter(res: Response): number | undefined {
	const raw = res.headers.get("Retry-After");
	if (raw === null || raw.trim() === "") return undefined;
	const seconds = Number.parseInt(raw, 10);
	return Number.isFinite(seconds) && seconds >= 0 ? seconds : undefined;
}

/** Pages the lobby picker reads per scope: a bound on a runaway total. */
const LOBBY_MAX_PAGES = 10;

/** Scopes the lobby picker reads, each on its own so none can starve another. */
const LOBBY_SCOPES: DeckScope[] = ["own", "friends", "public"];

/** The `GET /decks` URL of one query. */
function listUrl(query: DeckListQuery): string {
	const params = new URLSearchParams();
	if (query.scope !== undefined) params.set("scope", query.scope);
	const search = query.query?.trim() ?? "";
	if (search !== "") params.set("q", search);
	if (query.visibility !== undefined) params.set("visibility", query.visibility);
	params.set("limit", String(query.limit ?? LIST_LIMIT));
	params.set("offset", String(query.offset ?? 0));
	return `${DECKS_URL}?${params}`;
}

/**
 * @class StoreDecks
 * @brief Holds the browse list, the caller's slots and sends every deck request.
 */
export class StoreDecks implements SessionStore {
	/** The visible decks of the last successful list. */
	decks = $state<DeckRow[]>([]);

	/** Decks matching the last list's filters, across every page. */
	total = $state(0);

	/** Page size and offset the last list asked for. */
	pageSize = $state(LIST_LIMIT);
	offset = $state(0);

	/** Lifecycle of the browse list. */
	status = $state<DeckListStatus>("idle");

	/** The last list failure, for the error panel. */
	failure = $state<DeckFailure | null>(null);

	/** The caller's slots, or null before the first answer. */
	slots = $state<DeckSlots | null>(null);

	/** Lifecycle of the slot counter. */
	slotsStatus = $state<DeckSlotsStatus>("idle");

	/**
	 * True once any deck route answered, false once a route answered the
	 * feature-off 404, null before the first answer. A later 404 with a body
	 * is a missing deck only when this is true.
	 */
	#available: boolean | null = null;

	/** Counts list requests so only the newest one may write the page state. */
	#listTicket = 0;

	/** The scope of the last list request, so a tab switch can empty the page. */
	#scope: DeckScope | null = null;

	/** @brief Clears the previous account's decks and slots. */
	reset(): void {
		this.#listTicket++;
		this.#scope = null;
		this.decks = [];
		this.total = 0;
		this.pageSize = LIST_LIMIT;
		this.offset = 0;
		this.status = "idle";
		this.failure = null;
		this.slots = null;
		this.slotsStatus = "idle";
		this.#available = null;
	}

	/** True when the server proved the feature is on. */
	get available(): boolean {
		return this.#available === true;
	}

	/**
	 * @brief Reads one page of the decks this account may see: own, friends' and
	 * public. Without a query it reads the first page of the largest size.
	 */
	async listDecks(query: DeckListQuery = {}): Promise<DeckResult<DeckRow[]>> {
		// INFO: a refresh or a page turn keeps the rows on screen; a tab switch
		//       must not, or the new tab shows the old tab's rows and count.
		const scope = query.scope ?? null;
		if (scope !== this.#scope) {
			this.#scope = scope;
			this.decks = [];
			this.total = 0;
			this.status = "loading";
		} else if (this.decks.length === 0) {
			this.status = "loading";
		}
		this.failure = null;

		const ticket = ++this.#listTicket;
		const limit = query.limit ?? LIST_LIMIT;
		const offset = query.offset ?? 0;
		const result = await this.#request(listUrl(query), DeckListSchema, "GET");
		// INFO: a slower, older request must not replace a newer page.
		if (ticket !== this.#listTicket)
			return result.ok ? { ok: true, data: result.data.decks } : result;
		if (result.ok) {
			this.decks = result.data.decks;
			// INFO: only the first page reports a total; a later page keeps it,
			//       or at worst grows the lower bound the page implies.
			this.total = result.data.total ?? Math.max(this.total, offset + result.data.decks.length);
			this.pageSize = limit;
			this.offset = offset;
			this.status = "ready";
			return { ok: true, data: result.data.decks };
		}

		this.failure = result;
		this.status =
			result.code === "unavailable"
				? "unavailable"
				: result.code === "unauthorised"
					? "unauthorized"
					: result.code === "guest"
						? "guest"
						: "error";
		return result;
	}

	/**
	 * @brief Reads every visible deck page by page for the lobby picker, one
	 * scope at a time so a large catalogue cannot push the caller's own decks
	 * out. It keeps its own rows and never touches the browse list's decks,
	 * total or offset.
	 */
	async loadAllDecks(): Promise<DeckResult<DeckRow[]>> {
		const rows: DeckRow[] = [];
		const seen = new Set<number>();
		for (const scope of LOBBY_SCOPES) {
			const result = await this.#loadLobbyScope(scope, seen, rows);
			if (!result.ok) return result;
		}
		return { ok: true, data: rows };
	}

	/**
	 * Appends every page of one scope. A deck edited between two pages moves
	 * across the `updated_s DESC` order, so a page can repeat a row: the offset
	 * still advances by the rows the server sent, and a repeated id is kept once.
	 */
	async #loadLobbyScope(
		scope: DeckScope,
		seen: Set<number>,
		rows: DeckRow[]
	): Promise<DeckResult<null>> {
		// INFO: only the first page reports a total; the loop keeps it.
		let total: number | undefined;
		let fetched = 0;
		for (let page = 0; page < LOBBY_MAX_PAGES; page++) {
			const result = await this.#request(
				listUrl({ scope, limit: LIST_LIMIT, offset: fetched }),
				DeckListSchema,
				"GET"
			);
			if (!result.ok) return result;
			fetched += result.data.decks.length;
			for (const row of result.data.decks) {
				if (seen.has(row.deck_id)) continue;
				seen.add(row.deck_id);
				rows.push(row);
			}
			total ??= result.data.total;
			const bound = total ?? fetched;
			if (result.data.decks.length === 0 || fetched >= bound) break;
		}
		return { ok: true, data: null };
	}

	/** @brief Reads one deck with its availability for this account. */
	getDeck(deckId: number): Promise<DeckResult<DeckRow>> {
		return this.#deck(`${DECKS_URL}/${deckId}`);
	}

	/** @brief Reads one deck by its share code, whatever its visibility. */
	getDeckByCode(code: string): Promise<DeckResult<DeckRow>> {
		return this.#deck(`${DECKS_URL}/shared/${encodeURIComponent(code)}`);
	}

	/** @brief Reads the mod-provided base decks the editor builds from. */
	async loadBaseDecks(): Promise<DeckResult<DeckBaseDeck[]>> {
		const result = await this.#request(BASE_DECKS_URL, BaseDeckListSchema, "GET", undefined, false);
		return result.ok ? { ok: true, data: result.data.decks } : result;
	}

	/** @brief Reads the installed mods the editor offers as toggles. */
	async loadModCatalog(): Promise<DeckResult<DeckModRow[]>> {
		const result = await this.#request(MOD_CATALOG_URL, ModCatalogSchema, "GET", undefined, false);
		return result.ok ? { ok: true, data: result.data.mods } : result;
	}

	/** @brief Creates a deck from the editor's payload. */
	createDeck(payload: DeckPayload): Promise<DeckResult<DeckRow>> {
		return this.#deck(DECKS_URL, "POST", payload);
	}

	/** @brief Replaces an owned deck with the editor's payload. */
	updateDeck(deckId: number, payload: DeckPayload): Promise<DeckResult<DeckRow>> {
		return this.#deck(`${DECKS_URL}/${deckId}`, "PUT", payload);
	}

	/** @brief Copies a visible deck into the caller's slots. */
	copyDeck(deckId: number): Promise<DeckResult<DeckRow>> {
		return this.#deck(`${DECKS_URL}/${deckId}/copy`, "POST");
	}

	/** @brief Copies a code-shared deck into the caller's slots. */
	copySharedDeck(code: string): Promise<DeckResult<DeckRow>> {
		return this.#deck(`${DECKS_URL}/shared/${encodeURIComponent(code)}/copy`, "POST");
	}

	/** @brief Deletes an owned deck and frees its slot. */
	async deleteDeck(deckId: number): Promise<DeckResult<{ deck_id: number; deleted: true }>> {
		const result = await this.#request(`${DECKS_URL}/${deckId}`, DeletedSchema, "DELETE");
		if (result.ok) {
			this.decks = this.decks.filter((deck) => deck.deck_id !== deckId);
			this.total = Math.max(0, this.total - 1);
		}
		return result;
	}

	/** @brief Mints a share code, or returns the existing one. */
	mintShareCode(deckId: number): Promise<DeckResult<DeckShare>> {
		return this.#request(`${DECKS_URL}/${deckId}/share`, ShareSchema, "POST");
	}

	/** @brief Revokes a deck's share code at once. */
	revokeShareCode(deckId: number): Promise<DeckResult<{ deck_id: number; shared: false }>> {
		return this.#request(`${DECKS_URL}/${deckId}/share`, RevokedSchema, "DELETE");
	}

	/** @brief Reads the caller's slot count and the next slot's price. */
	async loadSlots(): Promise<DeckResult<DeckSlots>> {
		if (this.slots === null) this.slotsStatus = "loading";

		const result = await this.#request(`${DECKS_URL}/slots`, SlotsSchema, "GET");
		if (result.ok) {
			this.slots = result.data;
			this.slotsStatus = "ready";
			return { ok: true, data: result.data };
		}

		this.slotsStatus =
			result.code === "unavailable"
				? "unavailable"
				: result.code === "unauthorised" || result.code === "guest"
					? "guest"
					: "error";
		return result;
	}

	/** @brief Spends Blanks for the next slot, then reloads the slot counter. */
	async unlockSlot(requestId: string): Promise<DeckResult<DeckSlots | null>> {
		const result = await this.#request(
			`${DECKS_URL}/slots/unlock`,
			UnlockSchema,
			"POST",
			{ request_id: requestId },
			true,
			{ "X-Request-Id": requestId }
		);
		if (!result.ok) return result;

		const slots = await this.loadSlots();
		return slots.ok ? { ok: true, data: slots.data } : slots;
	}

	/** Reads a route that answers `{deck:{...}}`. */
	async #deck(
		url: string,
		method: "GET" | "POST" | "PUT" = "GET",
		body?: unknown
	): Promise<DeckResult<DeckRow>> {
		const result = await this.#request(url, DeckEnvelopeSchema, method, body);
		return result.ok ? { ok: true, data: result.data.deck } : result;
	}

	/**
	 * Sends one deck request.
	 *
	 * `trackAvailability` is false for the public catalog routes: they exist
	 * even when the account deck routes are switched off, so their answer must
	 * not decide whether the decks feature is available.
	 */
	async #request<T>(
		url: string,
		schema: z.ZodType<T>,
		method: "GET" | "POST" | "PUT" | "DELETE",
		body?: unknown,
		trackAvailability = true,
		extraHeaders: Record<string, string> = {}
	): Promise<DeckResult<T>> {
		try {
			const res = await fetch(url, {
				method,
				credentials: "include",
				headers: { "Content-Type": "application/json", ...extraHeaders },
				...(body === undefined ? {} : { body: JSON.stringify(body) })
			});
			const text = await res.text().catch(() => "");
			if (!res.ok) return this.#failure(res, text);

			let parsedJson: unknown = null;
			try {
				parsedJson = text.trim() === "" ? null : JSON.parse(text);
			} catch {
				return { ok: false, code: "server", detail: "", status: res.status };
			}
			const parsed = schema.safeParse(parsedJson);
			if (!parsed.success) {
				return { ok: false, code: "server", detail: "", status: res.status };
			}
			if (trackAvailability) this.#available = true;
			return { ok: true, data: parsed.data };
		} catch {
			return { ok: false, code: "network", detail: "" };
		}
	}

	/** Maps a non-2xx answer to a failure the screens can translate. */
	#failure(res: Response, text: string): DeckFailure {
		const body = readErrorBody(text);

		if (res.status === 401) {
			return { ok: false, code: "unauthorised", detail: body?.detail ?? "", status: 401 };
		}

		if (res.status === 403) {
			if (body?.code === "missing_mods") {
				return {
					ok: false,
					code: "missing_mods",
					detail: body.detail,
					status: 403,
					missing_mods: body.missing_mods
				};
			}
			return {
				ok: false,
				code: body?.code === "guest" ? "guest" : "forbidden",
				detail: body?.detail ?? "",
				status: 403
			};
		}

		if (res.status === 404) {
			// INFO: the feature-off answer has no body; a hidden deck has one
			// and answers exactly like a deck that never existed.
			if (body === null) {
				if (this.#available === true) {
					return { ok: false, code: "not_found", detail: "", status: 404 };
				}
				this.#available = false;
				return { ok: false, code: "unavailable", detail: "", status: 404 };
			}
			return { ok: false, code: "not_found", detail: body.detail, status: 404 };
		}

		if (res.status === 409) {
			return { ok: false, code: "slots_full", detail: body?.detail ?? "", status: 409 };
		}

		// INFO: a resolved deck over the server's card limit is a value error.
		//       The client cannot predict the limit, so the server's detail is
		//       the only authority and the editor surfaces it.
		if (res.status === 422) {
			return {
				ok: false,
				code: body?.code === "missing_mods" ? "missing_mods" : "invalid_input",
				detail: body?.detail ?? "",
				status: 422,
				...(body && body.missing_mods.length > 0 ? { missing_mods: body.missing_mods } : {})
			};
		}

		if (res.status === 402) {
			return { ok: false, code: "insufficient_cash", detail: body?.detail ?? "", status: 402 };
		}

		if (res.status === 429) {
			return {
				ok: false,
				code: "rate_limited",
				detail: body?.detail ?? "",
				status: 429,
				retry_after_s: readRetryAfter(res)
			};
		}

		if (res.status === 501) {
			return { ok: false, code: "unavailable", detail: body?.detail ?? "", status: 501 };
		}

		if (body && FAILURE_CODES.has(body.code)) {
			return {
				ok: false,
				code: body.code as DeckFailureCode,
				detail: body.detail,
				status: res.status,
				...(body.missing_mods.length === 0 ? {} : { missing_mods: body.missing_mods })
			};
		}

		return { ok: false, code: "server", detail: body?.detail ?? "", status: res.status };
	}
}

/** Singleton instance exported for the screens. */
export const storeDecks = new StoreDecks();
