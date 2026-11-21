/**
 * @file cardDefs.svelte.ts
 * @brief Client-side card kind table decoded from the `defs` match_event
 * packet.
 *
 * The backend emits `defs` (the full kind table) immediately followed by
 * `match_start` (which carries the digest of that table). This store keeps the
 * table in memory and exposes the two lookups the renderer needs:
 *
 *  - `(mod_index, kind_index) -> KindDef` — the `CompactCardV2` bit layout's
 *    identity indices (mod 8 bits / kind 12 bits / instance 12 bits).
 *  - `string_id -> KindDef` — the snapshot's `kind` string.
 *
 * `match_start.defs_digest` is compared against the ingested `defs.defs_digest`;
 * a mismatch drops the table rather than letting a stale face resolve.
 */

import { z } from "zod";
import { DefsPayloadSchema, MatchStartPayloadSchema } from "$lib/generated/schemas";
import type { FaceSlotVariant } from "$components/game/three/faceResolution";

/** @brief Declarative face as serialized in a `defs` kind entry. */
export interface KindFace {
	/** Face kind token: `text` | `image` | `emoji` | `blank`. */
	kind: string;
	/** `text` faces: the card's color. */
	color?: string;
	/** `text` / `emoji` faces: the value or glyph. */
	label?: string;
	/** `image` faces: the referenced asset bundle id. */
	art?: string;
	/** Layer composition. */
	art_mode?: "inset" | "replace" | "overlay";
	/** Art fit inside the target rect. */
	art_fit?: "contain" | "cover" | "stretch";
	/** Layers drawn over the art. */
	keep?: string[];
	/** Face content version — feeds the client face hash. */
	art_version?: number;
	/** Resolved asset variants per slot; file variants carry url+hash. */
	slots?: Record<string, FaceSlotVariant[]>;
}

/** @brief One surface a contribution fills. */
export interface ContributionSurfaceDef {
	/** Surface slot name. */
	mask: string;
	/** Colour channel the surface paints. */
	channel: "red" | "green" | "blue";
}

/**
 * @brief One slot contribution of a kind or member.
 *
 * The server omits internal error pointers and empty maps. `band` is always
 * stated, so a member contribution needs no owner-specific default.
 */
export interface ContributionDef {
	sprite?: string;
	tint?: string;
	shader?: string;
	/** Server-resolved shader address and hash for `shader`. */
	shader_url?: string;
	shader_hash?: string;
	/** Expression text; evaluated by the compositor for the current card. */
	when?: string;
	/** Raw authored `uParams` rows; the shader parser clamps them. */
	parameters: unknown;
	surfaces: Record<string, ContributionSurfaceDef>;
	band: "base" | "attribute" | "override" | "runtime";
	explicitOverride: boolean;
}

/** @brief Slot name to contribution. */
export type ContributionMap = Record<string, ContributionDef>;

/** @brief One top-level `defs.attributes` entry. */
export interface AttributeDef {
	/** Full `namespace:local` attribute id. */
	id: string;
	visibility: "public" | "owner" | "strict_owner" | "hidden";
	extensible: boolean;
}

/** @brief One top-level `defs.members` entry. */
export interface MemberDef {
	/** Full `namespace:local` member id. */
	id: string;
	/** Full attribute id the member belongs to. */
	attribute: string;
	/** Translation key the client resolves for the text layer. */
	display_name: string;
	order: number;
	tags: string[];
	/** Typed declarative data of the member, such as points. */
	properties: Record<string, unknown>;
	/** Slot to contribution, or null when the member contributes none. */
	contribute: ContributionMap | null;
}

/** @brief One top-level `defs.properties` entry. */
export interface PropertyDef {
	/** Full `namespace:local` property id. */
	id: string;
	scope: "card" | "seat" | "match";
	type: "int" | "float" | "boolean" | "string" | "member";
	/** Declarative default; its type follows `type`. */
	default: unknown;
	/** Optional `[low, high]` bound for an int or float property. */
	range?: [number, number];
	visibility: "public" | "owner" | "strict_owner" | "hidden";
	sync_to_clients: boolean;
	/** String enum, when `type` is `string`. */
	values?: string[];
	/** Attribute id, when `type` is `member`. */
	member_attribute?: string;
}

/** @brief One schema slot binding of a kind. */
export interface KindSlotDef {
	/** Slot name; defaults to the short attribute name. */
	name: string;
	/** Full attribute id the slot draws its member from. */
	attribute: string;
	/** Optional surface slot the member paints. */
	surface?: string;
}

/** @brief One row of the frozen kind table, keyed both ways. */
export interface KindDef {
	/** Position in the frozen match mod list (CompactCardV2 bits 31..24). */
	mod_index: number;
	/** Position in the owning mod's sorted kind list (bits 23..12). */
	kind_index: number;
	/** Full frozen kind id, e.g. `uni:red_5`. */
	string_id: string;
	/** Declarative face, always present (normalized to `blank` if omitted). */
	face: KindFace;
	/** Content tags declared by the card definition. */
	tags: string[];
	/** Schema slot bindings of the kind template, in declaration order. */
	slots: KindSlotDef[];
	/** Slot name to the full member id the generated card was dealt. */
	slot_members: Record<string, string>;
	/** Kind template contributions, or null when the template has none. */
	contribute: ContributionMap | null;
	/** Per-kind translation key; empty when the glossary derives one. */
	label_key: string;
	/** Per-kind translation key; empty when the glossary derives one. */
	description_key: string;
	/** Title template with `{slot}` placeholders; empty for the default. */
	title_format: string;
}

const RawVariantSchema = z.looseObject({
	tier: z.enum(["high", "medium", "low"]),
	url: z.string().optional(),
	hash: z.string().optional(),
	value: z.string().optional()
});

const RawFaceSchema = z.looseObject({
	kind: z.string().optional(),
	color: z.string().optional(),
	label: z.string().optional(),
	art: z.string().optional(),
	art_mode: z.enum(["inset", "replace", "overlay"]).optional(),
	art_fit: z.enum(["contain", "cover", "stretch"]).optional(),
	keep: z.array(z.string()).optional(),
	art_version: z.number().int().optional(),
	slots: z.record(z.string(), z.array(RawVariantSchema)).optional()
});

const RawSurfaceSchema = z.looseObject({
	mask: z.string(),
	channel: z.enum(["red", "green", "blue"])
});

const RawContributionSchema = z.looseObject({
	sprite: z.string().optional(),
	tint: z.string().optional(),
	shader: z.string().optional(),
	shader_url: z.string().optional(),
	shader_hash: z.string().optional(),
	when: z.string().optional(),
	parameters: z.unknown().optional(),
	surfaces: z.record(z.string(), RawSurfaceSchema).optional(),
	band: z.enum(["base", "attribute", "override", "runtime"]).optional(),
	explicit_override: z.boolean().optional()
});

const RawContributionMapSchema = z.record(z.string(), RawContributionSchema);

const RawSlotSchema = z.looseObject({
	name: z.string(),
	attribute: z.string(),
	surface: z.string().optional()
});

const RawKindSchema = z.looseObject({
	index: z.number().int(),
	string_id: z.string(),
	face: RawFaceSchema.optional(),
	tags: z.array(z.string()).optional(),
	slots: z.array(RawSlotSchema).optional(),
	slot_members: z.record(z.string(), z.string()).optional(),
	contribute: RawContributionMapSchema.nullable().optional(),
	label_key: z.string().optional(),
	description_key: z.string().optional(),
	title_format: z.string().optional()
});

const RawAttributeSchema = z.looseObject({
	id: z.string(),
	visibility: z.enum(["public", "owner", "strict_owner", "hidden"]),
	extensible: z.boolean()
});

const RawMemberSchema = z.looseObject({
	id: z.string(),
	attribute: z.string(),
	display_name: z.string().optional(),
	order: z.number().int().optional(),
	tags: z.array(z.string()).optional(),
	properties: z.record(z.string(), z.unknown()).optional(),
	contribute: RawContributionMapSchema.nullable().optional()
});

const RawPropertySchema = z.looseObject({
	id: z.string(),
	scope: z.enum(["card", "seat", "match"]),
	type: z.enum(["int", "float", "boolean", "string", "member"]),
	default: z.unknown(),
	range: z.tuple([z.number(), z.number()]).optional(),
	visibility: z.enum(["public", "owner", "strict_owner", "hidden"]),
	sync_to_clients: z.boolean(),
	values: z.array(z.string()).optional(),
	member_attribute: z.string().optional()
});

const RawModSchema = z.looseObject({
	id: z.string(),
	index: z.number().int(),
	version: z.string().optional(),
	hash: z.string().optional()
});

/**
 * @brief The cache key of a mod list: `id@version#hash` for each mod. A
 * changed version or a changed file hash gives a new key. A server that sends
 * no hash gives an empty hash part.
 */
export function modCacheKey(mods: readonly unknown[]): string {
	const parts: string[] = [];
	for (const rawMod of mods) {
		const mod = RawModSchema.safeParse(rawMod);
		if (!mod.success) continue;
		parts.push(`${mod.data.id}@${mod.data.version ?? ""}#${mod.data.hash ?? ""}`);
	}
	return parts.join("|");
}

interface DefsTable {
	cacheKey: string;
	digest: string;
	byIndex: Map<string, KindDef>;
	byStringId: Map<string, KindDef>;
	attributes: Map<string, AttributeDef>;
	members: Map<string, MemberDef>;
	properties: Map<string, PropertyDef>;
}

function indexKey(modIndex: number, kindIndex: number): string {
	return `${modIndex}:${kindIndex}`;
}

function normalizeFace(face: z.infer<typeof RawFaceSchema> | undefined): KindFace {
	if (!face) return { kind: "blank" };
	return {
		kind: face.kind ?? "blank",
		color: face.color,
		label: face.label,
		art: face.art,
		art_mode: face.art_mode,
		art_fit: face.art_fit,
		keep: face.keep,
		art_version: face.art_version,
		slots: face.slots
	};
}

function normalizeContribute(
	raw: z.infer<typeof RawContributionMapSchema> | null | undefined
): ContributionMap | null {
	if (!raw) return null;
	const entries = Object.entries(raw);
	if (entries.length === 0) return null;

	const out: ContributionMap = {};
	for (const [slot, contribution] of entries) {
		out[slot] = {
			sprite: contribution.sprite,
			tint: contribution.tint,
			shader: contribution.shader,
			shader_url: contribution.shader_url,
			shader_hash: contribution.shader_hash,
			when: contribution.when,
			parameters: contribution.parameters ?? [],
			surfaces: contribution.surfaces ?? {},
			band: contribution.band ?? "base",
			explicitOverride: contribution.explicit_override ?? false
		};
	}
	return out;
}

/**
 * @brief Builds the lookup maps from a validated `defs` payload.
 *
 * The wire `kinds` array is grouped by mod in frozen mod-list order and each
 * entry carries only its per-mod `kind_index`, so the owning
 * `mod_index` is recovered from the mod-list entry whose `id` is the
 * namespace prefix of the kind's `string_id` (`defs_builder.hpp`). If a mod
 * entry is missing, the positional grouping is used as a fallback.
 */
function buildTable(payload: z.infer<typeof DefsPayloadSchema>): DefsTable {
	const byIndex = new Map<string, KindDef>();
	const byStringId = new Map<string, KindDef>();
	const attributes = new Map<string, AttributeDef>();
	const members = new Map<string, MemberDef>();
	const properties = new Map<string, PropertyDef>();

	for (const rawAttribute of payload.attributes ?? []) {
		const attribute = RawAttributeSchema.safeParse(rawAttribute);
		if (!attribute.success) continue;
		attributes.set(attribute.data.id, {
			id: attribute.data.id,
			visibility: attribute.data.visibility,
			extensible: attribute.data.extensible
		});
	}

	for (const rawMember of payload.members ?? []) {
		const member = RawMemberSchema.safeParse(rawMember);
		if (!member.success) continue;
		members.set(member.data.id, {
			id: member.data.id,
			attribute: member.data.attribute,
			display_name: member.data.display_name ?? "",
			order: member.data.order ?? 0,
			tags: member.data.tags ?? [],
			properties: member.data.properties ?? {},
			contribute: normalizeContribute(member.data.contribute)
		});
	}

	for (const rawProperty of payload.properties ?? []) {
		const property = RawPropertySchema.safeParse(rawProperty);
		if (!property.success) continue;
		properties.set(property.data.id, {
			id: property.data.id,
			scope: property.data.scope,
			type: property.data.type,
			default: property.data.default,
			range: property.data.range,
			visibility: property.data.visibility,
			sync_to_clients: property.data.sync_to_clients,
			values: property.data.values,
			member_attribute: property.data.member_attribute
		});
	}

	const modIndexByNamespace = new Map<string, number>();
	for (const rawMod of payload.mods) {
		const mod = RawModSchema.safeParse(rawMod);
		if (mod.success) modIndexByNamespace.set(mod.data.id, mod.data.index);
	}

	let runIndex = -1;
	let lastNamespace: string | null = null;
	for (const rawKind of payload.kinds) {
		const kind = RawKindSchema.safeParse(rawKind);
		if (!kind.success) continue;

		const stringId = kind.data.string_id;
		const separator = stringId.indexOf(":");
		const namespace = separator === -1 ? "" : stringId.slice(0, separator);

		let modIndex = modIndexByNamespace.get(namespace);
		if (modIndex === undefined) {
			if (namespace !== lastNamespace) runIndex += 1;
			modIndex = runIndex;
		} else {
			runIndex = modIndex;
		}
		lastNamespace = namespace;

		const def: KindDef = {
			mod_index: modIndex,
			kind_index: kind.data.index,
			string_id: stringId,
			face: normalizeFace(kind.data.face),
			tags: kind.data.tags ?? [],
			slots: kind.data.slots ?? [],
			slot_members: kind.data.slot_members ?? {},
			contribute: normalizeContribute(kind.data.contribute),
			label_key: kind.data.label_key ?? "",
			description_key: kind.data.description_key ?? "",
			title_format: kind.data.title_format ?? ""
		};
		byIndex.set(indexKey(modIndex, kind.data.index), def);
		byStringId.set(stringId, def);
	}

	return {
		cacheKey: modCacheKey(payload.mods),
		digest: payload.defs_digest,
		byIndex,
		byStringId,
		attributes,
		members,
		properties
	};
}

/**
 * @class CardDefsStore
 * @brief Holds the decoded kind table and gates it on the `match_start`
 * digest. Lookups return `undefined` for anything not in the current table.
 */
class CardDefsStore {
	/** Digest of the active table, or null before a `defs` frame. */
	digest = $state<string | null>(null);

	/**
	 * Cache key of the active mod list (`id@version#hash` for each mod), or
	 * null before a `defs` frame. Caches of mod content key on it.
	 */
	cacheKey = $state<string | null>(null);

	/**
	 * Grows by one each time the cache key changes. A cache that holds mod
	 * content compares this number and drops its entries when it differs.
	 */
	cacheGeneration = $state(0);

	/**
	 * True iff the active table's digest equals the last digest a `match_start`
	 * confirmed. Written by the validation gate, not merely by table presence:
	 * a bare `defs` installs unconfirmed (`accepted` false) until a matching
	 * `match_start` arrives.
	 */
	accepted = $state(false);

	#table: DefsTable | null = null;

	/**
	 * Last digest a `match_start` confirmed. Retained across later frames (not
	 * cleared on success) so a subsequent lone `defs` is validated against it;
	 * a conflicting digest is rejected outright.
	 */
	#confirmedDigest: string | null = null;

	/** Latest `match_start` digest awaiting its `defs` frame (reordered packets). */
	#pendingDigest: string | null = null;

	/**
	 * @brief Ingests a `defs` packet and, when validated, (re)builds the kind
	 * table.
	 *
	 * Validation (the table is only ever installed from a validated frame):
	 *  - a pending `match_start` digest must equal this frame's digest (the
	 *    reordered-packet case; a match confirms the table);
	 *  - otherwise, when a digest was already confirmed, this frame's digest
	 *    must equal it — a conflicting table is dropped with a WARN so it can
	 *    never become a lookup source;
	 *  - with no confirmation yet the first table installs unconfirmed, to be
	 *    validated by the `match_start` that follows.
	 * @returns True when the table was installed.
	 */
	ingestDefs(raw: unknown): boolean {
		const parsed = DefsPayloadSchema.safeParse(raw);
		if (!parsed.success) {
			this.#devWarn("defs payload failed validation — ignoring", parsed.error.message);
			return false;
		}

		const table = buildTable(parsed.data);

		if (this.#pendingDigest !== null) {
			if (table.digest !== this.#pendingDigest) {
				this.#devWarn(
					"defs_digest does not match the pending match_start — ignoring stale defs table"
				);
				return false;
			}
			this.#confirmedDigest = table.digest;
			this.#pendingDigest = null;
			this.#install(table);
			return true;
		}

		if (this.#confirmedDigest !== null && table.digest !== this.#confirmedDigest) {
			this.#devWarn("defs_digest conflicts with the confirmed digest — ignoring stale defs table");
			return false;
		}

		this.#install(table);
		return true;
	}

	/**
	 * @brief Correlates a `match_start` with the ingested `defs` table.
	 *
	 * A matching digest confirms the table (and is retained); a mismatch drops
	 * the table so no face can resolve from a stale one, then awaits the `defs`
	 * frame carrying the `match_start` digest. If `defs` has not arrived yet,
	 * the digest is remembered and validated against the next `defs` frame.
	 * @returns True when the currently held table is confirmed.
	 */
	confirmMatchStart(raw: unknown): boolean {
		const parsed = MatchStartPayloadSchema.safeParse(raw);
		if (!parsed.success) {
			this.#devWarn("match_start payload failed validation — cannot confirm defs table");
			return false;
		}
		const digest = parsed.data.defs_digest;

		if (this.#table === null) {
			this.#pendingDigest = digest;
			this.#syncAccepted();
			this.#devWarn("match_start arrived before defs — defs table not yet available");
			return false;
		}

		if (this.#table.digest !== digest) {
			this.#devWarn("defs_digest mismatch — dropping stale defs table");
			this.#pendingDigest = digest;
			this.#clearTable();
			return false;
		}

		this.#confirmedDigest = digest;
		this.#pendingDigest = null;
		this.#syncAccepted();
		return true;
	}

	/** @brief Looks up a kind by its `CompactCardV2` mod/kind indices. */
	lookupByIndex(modIndex: number, kindIndex: number): KindDef | undefined {
		return this.#table?.byIndex.get(indexKey(modIndex, kindIndex));
	}

	/** @brief Looks up a kind by its full frozen string id. */
	lookupByStringId(stringId: string): KindDef | undefined {
		return this.#table?.byStringId.get(stringId);
	}

	/** @brief Every kind id in the active table, in wire order. */
	kindIds(): string[] {
		return [...(this.#table?.byStringId.keys() ?? [])];
	}

	/** @brief Looks up an attribute of the active card schema. */
	lookupAttribute(attributeId: string): AttributeDef | undefined {
		return this.#table?.attributes.get(attributeId);
	}

	/** @brief Looks up a member of the active card schema. */
	lookupMember(memberId: string): MemberDef | undefined {
		return this.#table?.members.get(memberId);
	}

	/** @brief Looks up a property of the active card schema. */
	lookupProperty(propertyId: string): PropertyDef | undefined {
		return this.#table?.properties.get(propertyId);
	}

	/** @brief Every member of one attribute, in declaration order. */
	membersOfAttribute(attributeId: string): MemberDef[] {
		const members: MemberDef[] = [];
		for (const member of this.#table?.members.values() ?? []) {
			if (member.attribute === attributeId) members.push(member);
		}
		return members;
	}

	/** @brief Drops the table, the confirmed digest and any pending digest. */
	reset(): void {
		this.#table = null;
		this.#confirmedDigest = null;
		this.#pendingDigest = null;
		this.digest = null;
		this.cacheKey = null;
		this.accepted = false;
	}

	#install(table: DefsTable): void {
		if (table.cacheKey !== this.cacheKey) this.cacheGeneration += 1;
		this.#table = table;
		this.cacheKey = table.cacheKey;
		this.digest = table.digest;
		this.#syncAccepted();
	}

	#syncAccepted(): void {
		this.accepted =
			this.#confirmedDigest !== null &&
			this.#table !== null &&
			this.#table.digest === this.#confirmedDigest;
	}

	#clearTable(): void {
		this.#table = null;
		this.digest = null;
		this.#syncAccepted();
	}

	#devWarn(message: string, detail?: string): void {
		if (import.meta.env.DEV) {
			console.warn(`[cardDefs] ${message}${detail ? `: ${detail}` : ""}`);
		}
	}
}

export const storeCardDefs = new CardDefsStore();
