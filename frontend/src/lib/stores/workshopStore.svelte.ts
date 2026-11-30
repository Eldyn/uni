/**
 * @file workshopStore.svelte.ts
 * @brief The Workshop's server-backed state. The client uploads a bundle as
 * opaque bytes with an `X-Request-Id` and renders the server's answers; it
 * never reads, validates or decrypts the file.
 */

import { z } from "zod";
import type { SessionStore } from "$stores/sessionStore";

/** Per-mod visibility the server accepts. */
export type WorkshopVisibility = "private" | "public" | "whitelist" | "friends";

/** Review state of one mod. */
export type WorkshopStatus = "draft" | "published" | "blocked" | "taken_down";

/** Lifecycle of the browse list. */
export type WorkshopListStatus =
	"idle" | "loading" | "ready" | "error" | "unavailable" | "unauthorized" | "guest";

/** Which rows a list call asks for: approved ones, or all of the caller's own. */
export type WorkshopListScope = "browse" | "mine";

/** The sort orders the server knows. */
export type WorkshopSort = "updated" | "newest" | "name" | "popular" | "players";

/** The time range `popular` counts new players in. Other sorts ignore it. */
export type WorkshopRange = "week" | "month" | "all";

/** Rows on one browse page. The server cuts a larger ask to its own cap. */
export const WORKSHOP_PAGE_SIZE = 24;

/** Rows in the featured row of the home view. */
export const WORKSHOP_FEATURED_SIZE = 4;

/** One list request. Every field is sent to the server; none filters on the client. */
export interface WorkshopListQuery {
	scope: WorkshopListScope;
	sort: WorkshopSort;
	/** One tag, or "" for all. */
	tag: string;
	/** Search text, or "" for none. */
	q: string;
	/** The range `popular` counts in; sent only with that sort. */
	range: WorkshopRange;
	/** One-based page of the result. */
	page: number;
	/** Rows per page. */
	pageSize: number;
}

/** A tag with the number of rows in the scope that carry it. */
export interface WorkshopTagFacet {
	tag: string;
	count: number;
}

/** The query a fresh browse screen starts on. */
export function defaultWorkshopQuery(scope: WorkshopListScope = "browse"): WorkshopListQuery {
	return {
		scope,
		sort: "updated",
		tag: "",
		q: "",
		range: "week",
		page: 1,
		pageSize: WORKSHOP_PAGE_SIZE
	};
}

/** The query string of `query`; empty fields are left out. */
export function workshopQueryString(query: WorkshopListQuery): string {
	const params = new URLSearchParams();
	params.set("scope", query.scope);
	params.set("sort", query.sort);
	if (query.sort === "popular") params.set("range", query.range);
	if (query.tag !== "") params.set("tag", query.tag);
	if (query.q.trim() !== "") params.set("q", query.q.trim());
	if (query.page > 1) params.set("page", String(query.page));
	if (query.pageSize > 1) params.set("page_size", String(query.pageSize));
	return params.toString();
}

/** The account that uploaded a mod. The bundle cannot claim another. */
export interface WorkshopAuthor {
	username: string;
}

/** One row of `GET /workshop/mods`. */
export interface WorkshopMod {
	mod_id: string;
	/** The shown name; the server sends `mod_id` when the row has none. */
	name: string;
	summary: string;
	/** Null when the account is gone or an old server sent no author. */
	author: WorkshopAuthor | null;
	/** Free-text credit from the bundle; null when it has none. */
	credits: string | null;
	/** Null means the client draws the generated capsule. */
	capsule_url: string | null;
	tags: string[];
	version: string;
	visibility: WorkshopVisibility;
	status: WorkshopStatus;
	bundle_bytes: number;
	updated_s: number;
	published_s: number;
	entitlement_required: boolean;
	owned: boolean;
	/** Players who hold it, all time. 0 from a server that sends none. */
	players: number;
}

/** One entry of a mod's version history. */
export interface WorkshopVersion {
	version: string;
	bundle_hash: string;
	bundle_bytes: number;
	created_s: number;
}

/** `GET /workshop/mods/:id`: a row plus its versions. */
export interface WorkshopModDetail extends WorkshopMod {
	/** Raw bundle markdown. A screen must sanitise it before it renders. */
	description_md: string;
	gallery_urls: string[];
	versions: WorkshopVersion[];
}

/** Why a request failed, in terms the screens can translate. */
export type WorkshopFailureCode =
	| "bad_json"
	| "request_id"
	| "exists"
	| "official_id"
	| "mod_id_mismatch"
	| "quota"
	| "invalid_bundle"
	| "invalid_art"
	| "too_many"
	| "request_id_reused"
	| "unauthorized"
	| "guest"
	| "forbidden"
	| "not_found"
	| "unavailable"
	| "storage"
	| "server"
	| "network";

/** A failed Workshop request. `detail` is the server's own explanation. */
export interface WorkshopFailure {
	ok: false;
	code: WorkshopFailureCode;
	detail: string;
	status?: number;
}

/** A Workshop request's outcome. */
export type WorkshopResult<T> = { ok: true; data: T } | WorkshopFailure;

/** Bytes sent so far, for the upload bar. */
export interface WorkshopUploadProgress {
	loaded: number;
	total: number;
	percent: number;
}

/** One player the whitelist search offers: the shown name and the username sent. */
export interface WorkshopUserRef {
	username: string;
	display_name: string;
}

const VisibilitySchema = z.enum(["private", "public", "whitelist", "friends"]);
const StatusSchema = z.enum(["draft", "published", "blocked", "taken_down"]);

const AuthorSchema = z.looseObject({ username: z.string() });

/**
 * Wire shape of one mod. Loose, so the server may add fields. The identity
 * fields are optional: a reply without them is the schema-1 shape.
 */
const RawModSchema = z.looseObject({
	mod_id: z.string().min(1),
	version: z.string(),
	visibility: VisibilitySchema,
	status: StatusSchema,
	bundle_bytes: z.number().int().nonnegative(),
	updated_s: z.number().int().nonnegative(),
	published_s: z.number().int().nonnegative(),
	entitlement_required: z.boolean(),
	owned: z.boolean(),
	players: z.number().int().nonnegative().optional(),
	name: z.string().optional(),
	summary: z.string().optional(),
	description_md: z.string().optional(),
	credits: z.string().nullish(),
	author: AuthorSchema.nullish(),
	capsule_url: z.string().nullish(),
	gallery_urls: z.array(z.string()).optional(),
	tags: z.array(z.string()).optional()
});

type RawMod = z.infer<typeof RawModSchema>;

/** Fills what a schema-1 row lacks, so every screen reads one shape. */
function normaliseMod(raw: RawMod): WorkshopMod {
	return {
		...raw,
		name: raw.name && raw.name !== "" ? raw.name : raw.mod_id,
		summary: raw.summary ?? "",
		author: raw.author ?? null,
		credits: raw.credits ?? null,
		capsule_url: raw.capsule_url ?? null,
		tags: raw.tags ?? [],
		players: raw.players ?? 0
	};
}

const ModSchema = RawModSchema.transform(normaliseMod);

const VersionSchema = z.looseObject({
	version: z.string(),
	bundle_hash: z.string(),
	bundle_bytes: z.number().int().nonnegative(),
	created_s: z.number().int().nonnegative()
});

const ModDetailSchema = RawModSchema.extend({
	versions: z.array(VersionSchema)
}).transform((raw): WorkshopModDetail => ({
	...normaliseMod(raw),
	description_md: raw.description_md ?? "",
	gallery_urls: raw.gallery_urls ?? [],
	versions: raw.versions
}));

/**
 * `GET /workshop/mods`. Schema 2 sends `items`; a reply with no `schema` is
 * the old `{mods}` shape and still reads, with identity left to the defaults.
 */
const FacetSchema = z.looseObject({
	tag: z.string(),
	count: z.number().int().nonnegative()
});

const ModListSchema = z
	.looseObject({
		schema: z.number().int().optional(),
		total: z.number().int().nonnegative().optional(),
		page: z.number().int().positive().optional(),
		page_size: z.number().int().positive().optional(),
		items: z.array(ModSchema).optional(),
		mods: z.array(ModSchema).optional(),
		facets: z.looseObject({ tags: z.array(FacetSchema).optional() }).optional()
	})
	.transform((reply) => {
		const mods = reply.items ?? reply.mods ?? [];
		return {
			mods,
			tags: (reply.facets?.tags ?? []) as WorkshopTagFacet[],
			// INFO: an old reply has no paging fields; it is one page of every row.
			total: reply.total ?? mods.length,
			page: reply.page ?? 1,
			pageSize: reply.page_size ?? Math.max(1, mods.length)
		};
	});

/** The error codes the server sends, mapped to their client meaning. */
const FAILURE_CODES = new Set<string>([
	"bad_json",
	"request_id",
	"request_id_reused",
	"exists",
	"official_id",
	"mod_id_mismatch",
	"quota",
	"invalid_bundle",
	"invalid_art",
	"too_many",
	"guest",
	"forbidden",
	"storage"
]);

const LIST_URL = "/workshop/mods";
const STRIP_SIZE = 6;
const MAX_REQUEST_ID_BYTES = 128;
const LOOKUP_LIMIT = 8;

/** A fresh idempotency key for one upload attempt. */
export function newRequestId(): string {
	const id = crypto.randomUUID();
	return id.length > MAX_REQUEST_ID_BYTES ? id.slice(0, MAX_REQUEST_ID_BYTES) : id;
}

/** The error body the server writes for a refused request. */
function readErrorBody(text: string): { code: string; detail: string } | null {
	if (text.trim() === "") return null;
	try {
		const body = JSON.parse(text) as { error?: unknown; detail?: unknown };
		return {
			code: typeof body.error === "string" ? body.error : "",
			detail: typeof body.detail === "string" ? body.detail : ""
		};
	} catch {
		return null;
	}
}

/**
 * @class StoreWorkshop
 * @brief Holds the browse list and sends every Workshop request.
 */
export class StoreWorkshop implements SessionStore {
	/** The public and owned mods of the last successful list. */
	mods = $state<WorkshopMod[]>([]);

	/** Tags of the list's scope with their counts, before tag and search narrow it. */
	tags = $state<WorkshopTagFacet[]>([]);

	/** The newest approved rows, for the home strip; empty until it loads. */
	strip = $state<WorkshopMod[]>([]);

	/**
	 * The most played approved rows that have at least one player, for the home
	 * row. The Workshop stores no editorial pick, so this is the only signal.
	 */
	featured = $state<WorkshopMod[]>([]);

	/** Rows that matched the last list query, over every page. */
	total = $state(0);

	/** The page the server answered, one-based. It may be below the page asked. */
	page = $state(1);

	/** Rows per page the server used. */
	pageSize = $state(WORKSHOP_PAGE_SIZE);

	/** Pages in the last result, never below one. */
	get pageCount(): number {
		return Math.max(1, Math.ceil(this.total / Math.max(1, this.pageSize)));
	}

	/** Lifecycle of the browse list. */
	status = $state<WorkshopListStatus>("idle");

	/** Counts list calls, so a slow old answer never replaces a newer one. */
	#listCall = 0;

	/** The last list failure, for the error panel. */
	failure = $state<WorkshopFailure | null>(null);

	/**
	 * True once any Workshop route answered, false once a route answered the
	 * feature-off 404, null before the first answer. A later 404 on a detail
	 * is a missing mod only when this is true.
	 */
	#available: boolean | null = null;

	/** @brief Clears the previous account's Workshop. */
	reset(): void {
		this.mods = [];
		this.tags = [];
		this.strip = [];
		this.featured = [];
		this.total = 0;
		this.page = 1;
		this.pageSize = WORKSHOP_PAGE_SIZE;
		this.status = "idle";
		this.failure = null;
		this.#available = null;
	}

	/** True when the server proved the feature is on. */
	get available(): boolean {
		return this.#available === true;
	}

	/**
	 * @brief Reads one list from the server. Search, tag and sort run there.
	 * @param query What to ask for; omitted reads the old unfiltered list.
	 */
	async listWorkshopMods(query?: WorkshopListQuery): Promise<WorkshopResult<WorkshopMod[]>> {
		// INFO: a refresh keeps the rows on screen; only the first load shows
		// the loading panel.
		if (this.mods.length === 0) this.status = "loading";
		this.failure = null;
		const call = ++this.#listCall;

		const url = query ? `${LIST_URL}?${workshopQueryString(query)}` : LIST_URL;
		const result = await this.#getJson(url, ModListSchema);
		// INFO: only the newest call may write state.
		if (call !== this.#listCall) {
			return result.ok ? { ok: true, data: result.data.mods } : result;
		}
		if (result.ok) {
			this.mods = result.data.mods;
			this.tags = result.data.tags;
			this.total = result.data.total;
			this.page = result.data.page;
			this.pageSize = result.data.pageSize;
			this.status = "ready";
			return { ok: true, data: result.data.mods };
		}

		this.failure = result;
		this.status =
			result.code === "unavailable"
				? "unavailable"
				: result.code === "unauthorized"
					? "unauthorized"
					: result.code === "guest"
						? "guest"
						: "error";
		return result;
	}

	/** @brief Reads the newest approved rows for the home strip. */
	async loadWorkshopStrip(count = STRIP_SIZE): Promise<void> {
		const result = await this.#getJson(
			`${LIST_URL}?${workshopQueryString({ ...defaultWorkshopQuery(), pageSize: count })}`,
			ModListSchema
		);
		this.strip = result.ok ? result.data.mods.slice(0, count) : [];
	}

	/**
	 * @brief Reads the most played approved rows for the home row.
	 *
	 * A row with no player never counts as played, so a Workshop that nobody has
	 * used yet shows no row instead of an arbitrary one.
	 */
	async loadWorkshopFeatured(count = WORKSHOP_FEATURED_SIZE): Promise<void> {
		const result = await this.#getJson(
			`${LIST_URL}?${workshopQueryString({
				...defaultWorkshopQuery(),
				sort: "players",
				pageSize: count
			})}`,
			ModListSchema
		);
		this.featured = result.ok
			? result.data.mods.filter((mod) => mod.players > 0).slice(0, count)
			: [];
	}

	/** @brief Reads one mod and its version list. */
	getWorkshopMod(modId: string): Promise<WorkshopResult<WorkshopModDetail>> {
		return this.#getJson(`${LIST_URL}/${encodeURIComponent(modId)}`, ModDetailSchema);
	}

	/**
	 * @brief Uploads a first version of `file`.
	 * @param file The publisher's bundle, sent as opaque bytes.
	 * @param requestId A fresh idempotency key for this attempt.
	 * @param onprogress Reports the bytes the browser has sent.
	 */
	uploadWorkshopMod(
		file: Blob,
		requestId: string,
		onprogress?: (progress: WorkshopUploadProgress) => void
	): Promise<WorkshopResult<WorkshopMod>> {
		return this.#sendBundle("POST", LIST_URL, file, requestId, onprogress);
	}

	/**
	 * @brief Uploads a new version of an existing mod.
	 * @param modId The mod the version belongs to; it must match the bundle id.
	 * @param file The publisher's bundle, sent as opaque bytes.
	 * @param requestId A fresh idempotency key for this attempt.
	 * @param onprogress Reports the bytes the browser has sent.
	 */
	uploadWorkshopVersion(
		modId: string,
		file: Blob,
		requestId: string,
		onprogress?: (progress: WorkshopUploadProgress) => void
	): Promise<WorkshopResult<WorkshopMod>> {
		return this.#sendBundle(
			"PUT",
			`${LIST_URL}/${encodeURIComponent(modId)}`,
			file,
			requestId,
			onprogress
		);
	}

	/** @brief Sets one mod's visibility; the server keeps the old value on failure. */
	setWorkshopVisibility(
		modId: string,
		visibility: WorkshopVisibility
	): Promise<WorkshopResult<{ mod_id: string; visibility: WorkshopVisibility }>> {
		const Schema = z.looseObject({ mod_id: z.string(), visibility: VisibilitySchema });
		return this.#postJson(
			`${LIST_URL}/${encodeURIComponent(modId)}/visibility`,
			{ visibility },
			Schema
		);
	}

	/**
	 * @brief Gets one mod for free. The server writes a free entitlement row.
	 *
	 * On success the list rows and the home strip take the answer in place, so
	 * no list refetch runs. A repeat is safe: the server writes nothing twice.
	 */
	async acquireWorkshopMod(
		modId: string
	): Promise<WorkshopResult<{ mod_id: string; owned: true; players: number }>> {
		const Schema = z.looseObject({
			mod_id: z.string(),
			owned: z.literal(true),
			players: z.number().int().nonnegative()
		});
		const result = await this.#postJson(
			`${LIST_URL}/${encodeURIComponent(modId)}/acquire`,
			{},
			Schema
		);
		if (result.ok) {
			const patch = (row: WorkshopMod): WorkshopMod =>
				row.mod_id === modId ? { ...row, owned: true, players: result.data.players } : row;
			this.mods = this.mods.map(patch);
			this.strip = this.strip.map(patch);
		}
		return result;
	}

	/** @brief Replaces one mod's whitelist with `usernames`. */
	setWorkshopAccess(
		modId: string,
		usernames: string[]
	): Promise<WorkshopResult<{ mod_id: string }>> {
		const Schema = z.looseObject({ mod_id: z.string() });
		return this.#postJson(`${LIST_URL}/${encodeURIComponent(modId)}/access`, { usernames }, Schema);
	}

	/**
	 * @brief Searches players by name for the whitelist picker.
	 *
	 * Rows carry the shown display name and the username the whitelist sends;
	 * no account id crosses this boundary. A server without the route answers
	 * not_found, which the picker reports as no such player.
	 */
	async lookupWorkshopUsers(
		query: string,
		limit = LOOKUP_LIMIT
	): Promise<WorkshopResult<WorkshopUserRef[]>> {
		const Schema = z
			.looseObject({
				results: z.array(
					z.looseObject({
						username: z.string().min(1),
						display_name: z.string().optional()
					})
				)
			})
			.transform((reply) =>
				reply.results.map((row) => ({
					username: row.username,
					display_name:
						row.display_name && row.display_name !== "" ? row.display_name : row.username
				}))
			);
		return this.#getJson(`/users/lookup?q=${encodeURIComponent(query)}&limit=${limit}`, Schema);
	}

	/** @brief Withdraws one mod. Open lobbies keep their staged copy. */
	async deleteWorkshopMod(
		modId: string
	): Promise<WorkshopResult<{ mod_id: string; deleted: true }>> {
		try {
			const res = await fetch(`${LIST_URL}/${encodeURIComponent(modId)}`, {
				method: "DELETE",
				credentials: "include",
				headers: { "Content-Type": "application/json" }
			});
			const text = await res.text().catch(() => "");
			if (!res.ok) return this.#failure(res, text);
			const parsed = z
				.looseObject({ mod_id: z.string(), deleted: z.literal(true) })
				.safeParse(text.trim() === "" ? null : JSON.parse(text));
			if (!parsed.success) return { ok: false, code: "server", detail: "" };
			this.#dropMod(modId);
			return { ok: true, data: parsed.data };
		} catch {
			return { ok: false, code: "network", detail: "" };
		}
	}

	/** Drops one mod from the cached browse list after a withdrawal. */
	#dropMod(modId: string): void {
		this.mods = this.mods.filter((mod) => mod.mod_id !== modId);
	}

	async #postJson<T>(url: string, body: unknown, schema: z.ZodType<T>): Promise<WorkshopResult<T>> {
		try {
			const res = await fetch(url, {
				method: "POST",
				credentials: "include",
				headers: { "Content-Type": "application/json" },
				body: JSON.stringify(body)
			});
			const text = await res.text().catch(() => "");
			if (!res.ok) return this.#failure(res, text);
			const parsed = schema.safeParse(text.trim() === "" ? null : JSON.parse(text));
			if (!parsed.success) return { ok: false, code: "server", detail: "" };
			return { ok: true, data: parsed.data };
		} catch {
			return { ok: false, code: "network", detail: "" };
		}
	}

	async #getJson<T>(url: string, schema: z.ZodType<T>): Promise<WorkshopResult<T>> {
		try {
			const res = await fetch(url, {
				credentials: "include",
				headers: { "Content-Type": "application/json" }
			});
			const text = await res.text().catch(() => "");
			if (!res.ok) return this.#failure(res, text);
			const parsed = schema.safeParse(text.trim() === "" ? null : JSON.parse(text));
			if (!parsed.success) return { ok: false, code: "server", detail: "" };
			this.#available = true;
			return { ok: true, data: parsed.data };
		} catch {
			return { ok: false, code: "network", detail: "" };
		}
	}

	/** Maps a non-2xx answer to a failure the screens can translate. */
	#failure(res: Response, text: string): WorkshopFailure {
		const body = readErrorBody(text);

		if (res.status === 401) {
			return { ok: false, code: "unauthorized", detail: body?.detail ?? "", status: 401 };
		}

		if (res.status === 404) {
			// INFO: a feature-off answer names itself; an older server sends no
			//       body, and a hidden mod answers like a missing one.
			if (body?.code === "disabled") {
				this.#available = false;
				return { ok: false, code: "unavailable", detail: body.detail, status: 404 };
			}
			if (body === null) {
				if (this.#available === true) {
					return { ok: false, code: "not_found", detail: "", status: 404 };
				}
				this.#available = false;
				return { ok: false, code: "unavailable", detail: "", status: 404 };
			}
			return { ok: false, code: "not_found", detail: body.detail, status: 404 };
		}

		if (res.status === 403) {
			return {
				ok: false,
				code: body?.code === "guest" ? "guest" : "forbidden",
				detail: body?.detail ?? "",
				status: 403
			};
		}

		if (body && FAILURE_CODES.has(body.code)) {
			return {
				ok: false,
				code: body.code as WorkshopFailureCode,
				detail: body.detail,
				status: res.status
			};
		}

		return {
			ok: false,
			code: res.status === 404 ? "not_found" : "server",
			detail: body?.detail ?? "",
			status: res.status
		};
	}

	/**
	 * Sends one bundle over XHR, because `fetch` reports no upload progress.
	 * The response is the same JSON the server writes for a normal request.
	 */
	#sendBundle(
		method: "POST" | "PUT",
		url: string,
		file: Blob,
		requestId: string,
		onprogress?: (progress: WorkshopUploadProgress) => void
	): Promise<WorkshopResult<WorkshopMod>> {
		return new Promise((resolve) => {
			let xhr: XMLHttpRequest;
			try {
				xhr = new XMLHttpRequest();
			} catch {
				resolve({ ok: false, code: "network", detail: "" });
				return;
			}

			xhr.open(method, url);
			xhr.withCredentials = true;
			xhr.setRequestHeader("Content-Type", "application/json");
			xhr.setRequestHeader("X-Request-Id", requestId);

			xhr.upload.onprogress = (event: ProgressEvent) => {
				if (!event.lengthComputable || event.total <= 0) return;
				onprogress?.({
					loaded: event.loaded,
					total: event.total,
					percent: Math.min(100, Math.round((event.loaded / event.total) * 100))
				});
			};

			xhr.onerror = () => resolve({ ok: false, code: "network", detail: "" });
			xhr.onload = () => {
				const status = xhr.status;
				const text = xhr.responseText ?? "";
				if (status >= 200 && status < 300) {
					let body: unknown = null;
					try {
						body = text.trim() === "" ? null : JSON.parse(text);
					} catch {
						body = null;
					}
					const parsed = ModSchema.safeParse(body);
					if (parsed.success) {
						this.#available = true;
						resolve({ ok: true, data: parsed.data });
						return;
					}
					resolve({ ok: false, code: "server", detail: "" });
					return;
				}
				const answer = new Response(null, { status });
				resolve(this.#failure(answer, text));
			};

			xhr.send(file);
		});
	}
}

/** Singleton instance exported for the screens. */
export const storeWorkshop = new StoreWorkshop();
