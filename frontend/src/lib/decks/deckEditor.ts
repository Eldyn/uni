/**
 * @file deckEditor.ts
 * @brief Pure helpers behind the deck editor: seeding the form from a base
 * deck, building the exact save payload, resolving card totals and finding
 * the mods this account cannot supply. No request is sent here.
 */

import type {
	DeckBaseDeck,
	DeckBaseSetting,
	DeckModRow,
	DeckPayload,
	DeckRow,
	DeckVisibility
} from "$stores/decksStore.svelte";

/** The server's documented name limit, in characters. */
export const DECK_NAME_LIMIT = 64;

/** The server's documented description limit, in characters. */
export const DECK_DESCRIPTION_LIMIT = 500;

/** Why the form cannot be sent yet, in terms the screen translates. */
export type DeckDraftError =
	"name_required" | "name_too_long" | "description_too_long" | "base_required";

/** The editor's live form state. `cards` and `settings` hold resolved values,
 * not only the changed ones. */
export interface DeckDraft {
	name: string;
	description: string;
	visibility: DeckVisibility;
	baseKey: string;
	mods: string[];
	cards: Record<string, number>;
	settings: Record<string, number>;
}

/** A mod row the editor can show as a toggle. */
export interface DeckModChoice {
	id: string;
	required: boolean;
	ok: boolean;
}

/** The server-authored lobby snapshot of the deck in use. */
export interface DeckSnapshot {
	id?: string;
	name?: string;
	namespace?: string;
	mods?: string[];
	cards?: unknown;
	settings?: Record<string, number>;
}

/** The inline lobby payload: a reference plus overrides, no deck metadata. */
export interface DeckInlinePayload {
	base_deck: string;
	mods: string[];
	overrides: { cards: Record<string, number>; settings: Record<string, number> };
}

/** The outcome of a lobby deck action, in terms the editor can translate. */
export interface DeckActionOutcome {
	ok: boolean;
	code?: string;
	detail?: string;
}

/** The canonical `namespace:id` form of a base deck. */
export function baseDeckKey(base: DeckBaseDeck): string {
	return base.id.includes(":") ? base.id : `${base.namespace}:${base.id}`;
}

/** The `namespace:id` key a lobby snapshot names. */
export function snapshotBaseKey(snapshot: DeckSnapshot | null): string {
	if (snapshot?.id === undefined || snapshot.id === "") return "";
	if (snapshot.id.includes(":")) return snapshot.id;
	return snapshot.namespace === undefined || snapshot.namespace === ""
		? snapshot.id
		: `${snapshot.namespace}:${snapshot.id}`;
}

/** The base deck a stored key names, in either the full or the local form. */
export function findBaseDeck(bases: DeckBaseDeck[], key: string): DeckBaseDeck | null {
	if (key.trim() === "") return null;
	return bases.find((base) => base.id === key || baseDeckKey(base) === key) ?? null;
}

/** Only the numeric values of a loose override map. */
function numericValues(values: Record<string, unknown>): Record<string, number> {
	const out: Record<string, number> = {};
	for (const [key, value] of Object.entries(values)) {
		if (typeof value === "number" && Number.isFinite(value)) out[key] = value;
	}
	return out;
}

/** Only the numeric values of a value whose shape is not yet known. */
function numericObject(value: unknown): Record<string, number> {
	if (value === null || typeof value !== "object") return {};
	return numericValues(value as Record<string, unknown>);
}

/** The base settings as resolved values, from the map or the declarations. */
export function baseDeckSettings(base: DeckBaseDeck | null): Record<string, number> {
	if (base === null) return {};
	if (Object.keys(base.settings).length > 0) return { ...base.settings };
	const resolved: Record<string, number> = {};
	for (const decl of base.setting_decls) resolved[decl.key] = decl.default;
	return resolved;
}

/** The settings the editor offers, from the declarations or the base map. */
export function baseDeckSettingDecls(base: DeckBaseDeck | null): DeckBaseSetting[] {
	if (base === null) return [];
	if (base.setting_decls.length > 0) {
		return [...base.setting_decls].sort((left, right) => left.key.localeCompare(right.key));
	}
	return Object.keys(base.settings)
		.sort()
		.map((key) => ({
			key,
			mod: "",
			label: key,
			unit: "",
			step: 1,
			default: base.settings[key]
		}));
}

/** The card kinds a base deck lists, sorted for a stable form. */
export function baseDeckCardKinds(base: DeckBaseDeck | null): string[] {
	return base === null ? [] : Object.keys(base.cards).sort();
}

/**
 * Seeds the form. A new deck starts from the base deck's own values; an
 * existing deck keeps its stored overrides on top of that base.
 */
export function seedDeckDraft(base: DeckBaseDeck | null, existing: DeckRow | null): DeckDraft {
	const overrides = existing?.overrides;
	return {
		name: existing?.name ?? "",
		description: existing?.description ?? "",
		visibility: existing?.visibility ?? "private",
		baseKey: base !== null ? baseDeckKey(base) : (existing?.base_deck ?? ""),
		mods: existing !== null ? [...existing.mods] : [...(base?.mods ?? [])],
		cards: {
			...(base?.cards ?? {}),
			...(overrides?.cards ?? {})
		},
		settings: {
			...baseDeckSettings(base),
			...(overrides === undefined ? {} : numericValues(overrides.settings))
		}
	};
}

/**
 * Seeds the inline editor from the lobby snapshot plus `active_mods`. The
 * snapshot is the server-authored resolved configuration, so its counts and
 * settings already include every override.
 */
export function seedDraftFromSnapshot(
	base: DeckBaseDeck | null,
	snapshot: DeckSnapshot | null,
	activeMods: string[]
): DeckDraft {
	return {
		...seedDeckDraft(base, null),
		baseKey: snapshotBaseKey(snapshot) || (base === null ? "" : baseDeckKey(base)),
		mods: [...new Set([...(base?.mods ?? []), ...(snapshot?.mods ?? []), ...activeMods])].sort(),
		cards: { ...(base?.cards ?? {}), ...numericObject(snapshot?.cards) },
		settings: {
			...baseDeckSettings(base),
			...numericObject(snapshot?.settings)
		}
	};
}

/**
 * Builds the body the routes accept. Only a value that differs from the base
 * deck becomes an override, so an unchanged deck stores empty overrides.
 */
export function buildDeckPayload(draft: DeckDraft, base: DeckBaseDeck | null): DeckPayload {
	const baseCards = base?.cards ?? {};
	const baseSettings = baseDeckSettings(base);

	const cards: Record<string, number> = {};
	for (const [kind, count] of Object.entries(draft.cards)) {
		if (!(kind in baseCards) || baseCards[kind] !== count) cards[kind] = count;
	}

	const settings: Record<string, number> = {};
	for (const [key, value] of Object.entries(draft.settings)) {
		if (!(key in baseSettings) || baseSettings[key] !== value) settings[key] = value;
	}

	return {
		name: draft.name.trim(),
		description: draft.description.trim(),
		visibility: draft.visibility,
		base_deck: draft.baseKey,
		mods: [...new Set(draft.mods)].sort(),
		overrides: { cards, settings }
	};
}

/** The inline lobby body: the same reference and overrides, no metadata. */
export function buildInlineDeckPayload(
	draft: DeckDraft,
	base: DeckBaseDeck | null
): DeckInlinePayload {
	const payload = buildDeckPayload(draft, base);
	return {
		base_deck: payload.base_deck,
		mods: payload.mods,
		overrides: payload.overrides
	};
}

/**
 * The resolved total from a base deck's card counts and a card override map.
 * Null when the base deck sent no counts, so the caller shows a dash instead
 * of inventing a total.
 */
export function resolvedCardTotal(
	base: DeckBaseDeck | null,
	cards: Record<string, number>
): number | null {
	if (base === null || Object.keys(base.cards).length === 0) return null;
	let total = 0;
	for (const kind of Object.keys(base.cards)) total += cards[kind] ?? base.cards[kind];
	return total;
}

/** The editor's resolved total; see `resolvedCardTotal`. */
export function totalCards(draft: DeckDraft, base: DeckBaseDeck | null): number | null {
	return resolvedCardTotal(base, draft.cards);
}

/** The selected mods this server cannot supply. */
export function missingMods(draft: DeckDraft, catalog: DeckModRow[]): string[] {
	const available = new Set(catalog.filter((row) => row.ok).map((row) => row.id));
	return [...new Set(draft.mods.filter((id) => !available.has(id)))].sort();
}

/** The toggles the editor shows: required base mods plus installed mods. */
export function modChoices(base: DeckBaseDeck | null, catalog: DeckModRow[]): DeckModChoice[] {
	const required = new Set(base?.mods ?? []);
	const byId = new Map(catalog.map((row) => [row.id, row]));
	const ids = [...new Set([...required, ...byId.keys()])].sort();
	return ids.map((id) => ({
		id,
		required: required.has(id),
		ok: byId.get(id)?.ok ?? false
	}));
}

/** Counts code points, as the server does, not UTF-16 units. */
function codePoints(value: string): number {
	return [...value].length;
}

/** The form errors that block a save. */
export function validateDeckDraft(draft: DeckDraft): DeckDraftError[] {
	const errors: DeckDraftError[] = [];
	const name = draft.name.trim();
	if (name === "") errors.push("name_required");
	else if (codePoints(name) > DECK_NAME_LIMIT) errors.push("name_too_long");
	if (codePoints(draft.description) > DECK_DESCRIPTION_LIMIT) errors.push("description_too_long");
	if (draft.baseKey.trim() === "") errors.push("base_required");
	return errors;
}

/** The inline editor has no metadata, so only the base deck is required. */
export function validateInlineDraft(draft: DeckDraft): DeckDraftError[] {
	return draft.baseKey.trim() === "" ? ["base_required"] : [];
}
