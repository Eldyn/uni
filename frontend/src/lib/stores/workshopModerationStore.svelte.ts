/**
 * @file workshopModerationStore.svelte.ts
 * @brief Operator-only Workshop moderation state, read against the routes in
 * `workshop_controller.cpp`. A non-operator gets a bare 404 from every one of
 * them, so the store folds that answer into one "not available" code and the
 * screens never name the route that refused them.
 */

import { z } from "zod";

/**
 * Where one mod's current version sits in review. These are the server's own
 * words; `draft` is the queue state, `blocked` a script-side ban the operator
 * surface never lists.
 */
export type ModerationItemStatus = "draft" | "published" | "rejected" | "taken_down" | "blocked";

/** Why a moderation request failed, in terms the screen can translate. */
export type ModerationFailureCode =
	| "not_available"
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
	/** The author's account name, or null when the row has no account. */
	author: string | null;
	version: string;
	visibility: string;
	status: ModerationItemStatus;
	bundle_bytes: number;
	created_s: number;
	updated_s: number;
	/** True when the mod already carries more than one version. */
	update: boolean;
}

/** One page of the review queue. */
export interface ModerationQueuePage {
	items: ModerationQueueItem[];
	page: number;
	page_size: number;
	/** Every row waiting for review, not the rows on this page. */
	total: number;
}

/** One entry of a mod's version history. */
export interface ModerationVersion {
	version: string;
	bundle_hash: string;
	bundle_bytes: number;
	created_s: number;
}

/** The art the bundle carries, already addressed by the server. */
export interface ModerationArt {
	available: boolean;
	capsule_url: string | null;
	gallery_urls: string[];
}

/** `GET /workshop/moderation/items/:id`: everything the operator reviews. */
export interface ModerationPreview {
	mod_id: string;
	name: string;
	author: string | null;
	version: string;
	visibility: string;
	status: ModerationItemStatus;
	bundle_bytes: number;
	created_s: number;
	updated_s: number;
	update: boolean;
	summary: string;
	/** Raw bundle text; a screen renders it as text and never as markup. */
	description_md: string;
	credits: string | null;
	tags: string[];
	published_s: number;
	needs_identity: boolean;
	art: ModerationArt;
	versions: ModerationVersion[];
}

/** The new status a decided item takes. */
export interface ModerationActionReply {
	mod_id: string;
	action: "approve" | "reject" | "takedown";
	status: ModerationItemStatus;
}

/** Rows requested per queue page. The server defaults to the same value. */
export const MODERATION_PAGE_SIZE = 20;

const QUEUE_URL = "/workshop/moderation/queue";
const ITEM_URL = "/workshop/moderation/items";

const StatusSchema = z.enum(["draft", "published", "rejected", "taken_down", "blocked"]);

const AuthorSchema = z.looseObject({ username: z.string() }).nullable();

const QueueRowSchema = z.looseObject({
	mod_id: z.string().min(1),
	name: z.string().min(1),
	author: AuthorSchema,
	version: z.string(),
	visibility: z.string(),
	status: StatusSchema,
	bundle_bytes: z.number().int().nonnegative(),
	created_s: z.number().int().nonnegative(),
	updated_s: z.number().int().nonnegative(),
	update: z.boolean()
});

type RawQueueRow = z.infer<typeof QueueRowSchema>;

/** Flattens the author object the queue and preview both send. */
function authorName(raw: RawQueueRow["author"]): string | null {
	return raw === null ? null : raw.username;
}

function toQueueItem(raw: RawQueueRow): ModerationQueueItem {
	return {
		mod_id: raw.mod_id,
		name: raw.name,
		author: authorName(raw.author),
		version: raw.version,
		visibility: raw.visibility,
		status: raw.status,
		bundle_bytes: raw.bundle_bytes,
		created_s: raw.created_s,
		updated_s: raw.updated_s,
		update: raw.update
	};
}

/** `GET /workshop/moderation/queue`: one page of waiting drafts, oldest first. */
const QueueReplySchema = z
	.looseObject({
		total: z.number().int().nonnegative(),
		page: z.number().int().positive(),
		page_size: z.number().int().positive(),
		items: z.array(QueueRowSchema)
	})
	.transform((reply): ModerationQueuePage => ({
		items: reply.items.map(toQueueItem),
		page: reply.page,
		page_size: reply.page_size,
		total: reply.total
	}));

const VersionSchema = z.looseObject({
	version: z.string(),
	bundle_hash: z.string(),
	bundle_bytes: z.number().int().nonnegative(),
	created_s: z.number().int().nonnegative()
});

/** `GET /workshop/moderation/items/:id`: the queue row plus the review copy. */
const PreviewSchema = z
	.looseObject({
		...QueueRowSchema.shape,
		summary: z.string(),
		description_md: z.string(),
		credits: z.string().nullable(),
		tags: z.array(z.string()),
		published_s: z.number().int().nonnegative(),
		needs_identity: z.boolean(),
		art: z.looseObject({
			available: z.boolean(),
			capsule_url: z.string().nullable(),
			gallery_urls: z.array(z.string())
		}),
		versions: z.array(VersionSchema)
	})
	.transform((raw): ModerationPreview => ({
		...toQueueItem(raw),
		summary: raw.summary,
		description_md: raw.description_md,
		credits: raw.credits,
		tags: raw.tags,
		published_s: raw.published_s,
		needs_identity: raw.needs_identity,
		art: raw.art,
		versions: raw.versions
	}));

/** The reply to approve, reject or takedown. */
const ActionReplySchema = z.looseObject({
	mod_id: z.string().min(1),
	action: z.enum(["approve", "reject", "takedown"]),
	status: StatusSchema
});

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
	 * True once any moderation route answered 2xx. A 404 is a missing item
	 * only when this is true; otherwise it is the bare answer every route
	 * gives a caller who may not moderate.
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

	/** @brief Publishes the pending version. The route reads no body. */
	approve(modId: string): Promise<ModerationResult<ModerationActionReply>> {
		return this.#postAction(modId, "approve", null);
	}

	/** @brief Rejects the pending version; the reason reaches the author. */
	reject(modId: string, reason: string): Promise<ModerationResult<ModerationActionReply>> {
		return this.#postAction(modId, "reject", reason);
	}

	/** @brief Takes a published item down; the reason reaches the author. */
	takedown(modId: string, reason: string): Promise<ModerationResult<ModerationActionReply>> {
		return this.#postAction(modId, "takedown", reason);
	}

	#postAction(
		modId: string,
		action: "approve" | "reject" | "takedown",
		reason: string | null
	): Promise<ModerationResult<ModerationActionReply>> {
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
			let body: unknown = null;
			try {
				body = text.trim() === "" ? null : JSON.parse(text);
			} catch {
				return { ok: false, code: "server" };
			}
			const parsed = schema.safeParse(body);
			if (!parsed.success) return { ok: false, code: "server" };
			this.#available = true;
			return { ok: true, data: parsed.data };
		} catch {
			return { ok: false, code: "network" };
		}
	}

	async #postJson(url: string, body: unknown): Promise<ModerationResult<ModerationActionReply>> {
		try {
			const res = await fetch(url, {
				method: "POST",
				credentials: "include",
				headers: { "Content-Type": "application/json" },
				body: JSON.stringify(body)
			});
			const text = await res.text().catch(() => "");
			if (!res.ok) return this.#failure(res, text);
			let reply: unknown = null;
			try {
				reply = text.trim() === "" ? null : JSON.parse(text);
			} catch {
				return { ok: false, code: "server" };
			}
			const parsed = ActionReplySchema.safeParse(reply);
			if (!parsed.success) return { ok: false, code: "server" };
			this.#available = true;
			return { ok: true, data: parsed.data };
		} catch {
			return { ok: false, code: "network" };
		}
	}

	/**
	 * Maps a non-2xx answer to a failure the screen can translate. The routes
	 * answer 404 to every non-operator, `{"error":"disabled"}` to an operator
	 * when the Workshop is off, and `{"error":"moderation"}` with 404, 409 or
	 * 422 once the store refuses a decision.
	 */
	#failure(res: Response, text: string): ModerationFailure {
		const code = readErrorCode(text);

		if (res.status === 404) {
			if (code === "disabled") {
				this.#available = false;
				return { ok: false, code: "not_available", status: 404 };
			}
			if (this.#available === true) return { ok: false, code: "not_found", status: 404 };
			this.#available = false;
			return { ok: false, code: "not_available", status: 404 };
		}
		if (res.status === 409) return { ok: false, code: "conflict", status: 409 };
		if (res.status === 422) return { ok: false, code: "reason_invalid", status: 422 };
		if (res.status === 400) {
			if (code === "reason_required") return { ok: false, code: "reason_required", status: 400 };
			if (code === "reason_too_long") return { ok: false, code: "reason_invalid", status: 400 };
		}
		return { ok: false, code: "server", status: res.status };
	}
}

/** Singleton instance exported for the screens. */
export const storeWorkshopModeration = new StoreWorkshopModeration();
