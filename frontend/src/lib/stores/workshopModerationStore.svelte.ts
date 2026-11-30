/**
 * @file workshopModerationStore.svelte.ts
 * @brief Operator-only Workshop moderation state. The routes answer 404 to a
 * non-operator, so the store folds that answer into one "not available" code
 * and the screens never name the route that refused them.
 */

import { z } from "zod";

/** Where one mod's current version sits in review. */
export type ModerationItemStatus = "pending" | "published" | "rejected" | "taken_down";

/** Why a moderation request failed, in terms the screen can translate. */
export type ModerationFailureCode =
	| "not_available"
	| "unauthorized"
	| "forbidden"
	| "not_found"
	| "reason_required"
	| "reason_invalid"
	| "conflict"
	| "server"
	| "network";

/** A failed moderation request. The server's own detail is not shown. */
export interface ModerationFailure {
	ok: false;
	code: ModerationFailureCode;
	status?: number;
}

/** A moderation request's outcome. */
export type ModerationResult<T> = { ok: true; data: T } | ModerationFailure;

/** One row of the review queue. */
export interface ModerationQueueItem {
	mod_id: string;
	name: string;
	/** The account name, or null when the account is gone. */
	author: string | null;
	version: string;
	updated_s: number;
	status: ModerationItemStatus;
}

/** One page of the review queue. `total` is null when the server omits it. */
export interface ModerationQueuePage {
	items: ModerationQueueItem[];
	page: number;
	page_size: number;
	total: number | null;
}

/** One entry of a mod's version history. */
export interface ModerationVersion {
	version: string;
	status: ModerationItemStatus;
	bundle_bytes: number;
	created_s: number;
}

/** `GET /workshop/moderation/items/:id`: everything the operator reviews. */
export interface ModerationPreview {
	mod_id: string;
	name: string;
	author: string | null;
	version: string;
	status: ModerationItemStatus;
	updated_s: number;
	/** Plain text; a screen renders it as text and never as markup. */
	description: string;
	/** The capsule route, or null when the bundle carries no art. */
	art_url: string | null;
	art_available: boolean;
	bundle_bytes: number;
	versions: ModerationVersion[];
}

/** Rows requested per queue page. */
export const MODERATION_PAGE_SIZE = 20;

const QUEUE_URL = "/workshop/moderation/queue";
const ITEM_URL = "/workshop/moderation/items";

const AuthorSchema = z
	.union([z.string(), z.looseObject({ username: z.string() })])
	.nullish();

type RawAuthor = z.infer<typeof AuthorSchema>;

/** Maps the server's status word onto the four the screen shows. */
function normaliseStatus(value: string | undefined): ModerationItemStatus {
	switch (value) {
		case "published":
		case "approved":
		case "live":
			return "published";
		case "rejected":
			return "rejected";
		case "taken_down":
		case "takedown":
		case "blocked":
			return "taken_down";
		default:
			return "pending";
	}
}

/** Reads an author name from either the object or the bare-string shape. */
function authorName(raw: RawAuthor): string | null {
	if (raw == null) return null;
	if (typeof raw === "string") return raw.trim() === "" ? null : raw;
	return raw.username;
}

const RawQueueItemSchema = z.looseObject({
	mod_id: z.string().min(1),
	version: z.string().optional(),
	name: z.string().nullish(),
	author: AuthorSchema,
	updated_s: z.number().int().nonnegative().optional(),
	status: z.string().optional()
});

type RawQueueItem = z.infer<typeof RawQueueItemSchema>;

function normaliseQueueItem(raw: RawQueueItem): ModerationQueueItem {
	return {
		mod_id: raw.mod_id,
		name: raw.name && raw.name !== "" ? raw.name : raw.mod_id,
		author: authorName(raw.author),
		version: raw.version ?? "",
		updated_s: raw.updated_s ?? 0,
		status: normaliseStatus(raw.status)
	};
}

/**
 * `GET /workshop/moderation/queue`. Schema 1 sends `items`; an older or
 * alternative reply may send `mods`, so both read.
 */
const QueueReplySchema = z
	.looseObject({
		items: z.array(RawQueueItemSchema).optional(),
		mods: z.array(RawQueueItemSchema).optional(),
		page: z.number().int().positive().optional(),
		page_size: z.number().int().positive().optional(),
		total: z.number().int().nonnegative().optional()
	})
	.transform(
		(reply): ModerationQueuePage => ({
			items: (reply.items ?? reply.mods ?? []).map(normaliseQueueItem),
			page: reply.page ?? 1,
			page_size: reply.page_size ?? MODERATION_PAGE_SIZE,
			total: reply.total ?? null
		})
	);

const RawVersionSchema = z.looseObject({
	version: z.string(),
	status: z.string().optional(),
	bundle_bytes: z.number().int().nonnegative().optional(),
	created_s: z.number().int().nonnegative().optional()
});

/** The preview reply; identity and art fields are optional and defaulted. */
const PreviewSchema = z
	.looseObject({
		mod_id: z.string().min(1),
		name: z.string().nullish(),
		author: AuthorSchema,
		version: z.string().optional(),
		status: z.string().optional(),
		updated_s: z.number().int().nonnegative().optional(),
		description_md: z.string().nullish(),
		description: z.string().nullish(),
		art_url: z.string().nullish(),
		capsule_url: z.string().nullish(),
		capsule_hash: z.string().nullish(),
		art_available: z.boolean().optional(),
		bundle_bytes: z.number().int().nonnegative().optional(),
		size_bytes: z.number().int().nonnegative().optional(),
		versions: z.array(RawVersionSchema).optional()
	})
	.transform((raw): ModerationPreview => {
		// INFO: a reply may send a capsule hash instead of a ready URL; the
		//       public asset route serves it and names no operator route.
		const art_url =
			raw.art_url ??
			raw.capsule_url ??
			(raw.capsule_hash ? `/workshop/assets/${encodeURIComponent(raw.capsule_hash)}` : null);
		return {
			mod_id: raw.mod_id,
			name: raw.name && raw.name !== "" ? raw.name : raw.mod_id,
			author: authorName(raw.author),
			version: raw.version ?? "",
			status: normaliseStatus(raw.status),
			updated_s: raw.updated_s ?? 0,
			description: raw.description_md ?? raw.description ?? "",
			art_url,
			art_available: raw.art_available ?? art_url !== null,
			bundle_bytes: raw.bundle_bytes ?? raw.size_bytes ?? 0,
			versions: (raw.versions ?? []).map((version) => ({
				version: version.version,
				status: normaliseStatus(version.status),
				bundle_bytes: version.bundle_bytes ?? 0,
				created_s: version.created_s ?? 0
			}))
		};
	});

/** The action codes the server may send, mapped to their client meaning. */
const ACTION_CODES: Record<string, ModerationFailureCode> = {
	reason_required: "reason_required",
	missing_reason: "reason_required",
	invalid_reason: "reason_invalid",
	reason_too_long: "reason_invalid",
	not_found: "not_found",
	conflict: "conflict",
	wrong_status: "conflict",
	stale: "conflict",
	not_available: "not_available",
	disabled: "not_available"
};

/** Reads the `error` code from a refused request without trusting the body. */
function readErrorCode(text: string): string {
	if (text.trim() === "") return "";
	try {
		const body = JSON.parse(text) as { error?: unknown };
		return typeof body.error === "string" ? body.error : "";
	} catch {
		return "";
	}
}

/**
 * @class StoreWorkshopModeration
 * @brief Sends every moderation request and remembers whether this account
 * may moderate. The screen owns the view state; this store owns the answers.
 */
export class StoreWorkshopModeration {
	/**
	 * True once a moderation route answered, false once it answered 404,
	 * null before the first probe. The Workshop tab appears only on true.
	 */
	operator = $state<boolean | null>(null);

	/**
	 * True once any moderation route answered 2xx. A later 404 is a missing
	 * item only when this is true; otherwise it is the hidden-route answer.
	 */
	#available: boolean | null = null;

	/** @brief Forgets the previous account's operator grant. */
	reset(): void {
		this.operator = null;
		this.#available = null;
	}

	/** @brief Asks the queue whether this account may moderate. */
	async probeOperator(): Promise<boolean> {
		const result = await this.listQueue(1);
		this.operator = result.ok;
		return result.ok;
	}

	/** @brief Reads one page of items awaiting review. */
	listQueue(page = 1): Promise<ModerationResult<ModerationQueuePage>> {
		const query = `?page=${page}&page_size=${MODERATION_PAGE_SIZE}`;
		return this.#getJson(`${QUEUE_URL}${query}`, QueueReplySchema);
	}

	/** @brief Reads one item's identity, description, art and versions. */
	getPreview(modId: string): Promise<ModerationResult<ModerationPreview>> {
		return this.#getJson(`${ITEM_URL}/${encodeURIComponent(modId)}`, PreviewSchema);
	}

	/** @brief Publishes the pending version. */
	approve(modId: string): Promise<ModerationResult<true>> {
		return this.#postAction(modId, "approve", null);
	}

	/** @brief Rejects the pending version; the reason reaches the author. */
	reject(modId: string, reason: string): Promise<ModerationResult<true>> {
		return this.#postAction(modId, "reject", reason);
	}

	/** @brief Takes a published item down; the reason reaches the author. */
	takedown(modId: string, reason: string): Promise<ModerationResult<true>> {
		return this.#postAction(modId, "takedown", reason);
	}

	#postAction(
		modId: string,
		action: "approve" | "reject" | "takedown",
		reason: string | null
	): Promise<ModerationResult<true>> {
		const url = `${ITEM_URL}/${encodeURIComponent(modId)}/${action}`;
		return this.#postJson(url, reason === null ? {} : { reason: reason.trim() });
	}

	async #getJson<T>(url: string, schema: z.ZodType<T>): Promise<ModerationResult<T>> {
		try {
			const res = await fetch(url, {
				credentials: "include",
				headers: { "Content-Type": "application/json" }
			});
			const text = await res.text().catch(() => "");
			if (!res.ok) return this.#failure(res, text);
			const parsed = schema.safeParse(text.trim() === "" ? null : JSON.parse(text));
			if (!parsed.success) return { ok: false, code: "server" };
			this.#available = true;
			return { ok: true, data: parsed.data };
		} catch {
			return { ok: false, code: "network" };
		}
	}

	async #postJson(url: string, body: unknown): Promise<ModerationResult<true>> {
		try {
			const res = await fetch(url, {
				method: "POST",
				credentials: "include",
				headers: { "Content-Type": "application/json" },
				body: JSON.stringify(body)
			});
			const text = await res.text().catch(() => "");
			if (!res.ok) return this.#failure(res, text);
			this.#available = true;
			return { ok: true, data: true };
		} catch {
			return { ok: false, code: "network" };
		}
	}

	/** Maps a non-2xx answer to a failure the screen can translate. */
	#failure(res: Response, text: string): ModerationFailure {
		if (res.status === 401) return { ok: false, code: "unauthorized", status: 401 };
		if (res.status === 403) return { ok: false, code: "forbidden", status: 403 };

		if (res.status === 404) {
			if (this.#available === true) {
				return { ok: false, code: "not_found", status: 404 };
			}
			this.#available = false;
			return { ok: false, code: "not_available", status: 404 };
		}

		const code = readErrorCode(text);
		const mapped = ACTION_CODES[code];
		if (mapped) return { ok: false, code: mapped, status: res.status };

		return { ok: false, code: "server", status: res.status };
	}
}

/** Singleton instance exported for the screens. */
export const storeWorkshopModeration = new StoreWorkshopModeration();
