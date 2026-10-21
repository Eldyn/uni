/**
 * @file cardDescriptions.ts
 * @brief Rich card descriptions and titles with glossary hypertext markup.
 *
 * The texts of a card kind live in the `uni` mod, keyed per kind template:
 * `uni:skip.label`, `uni:numbered.description` and so on. A kind declares its
 * keys in `defs`; the placeholders (`{color}`, `{value}`) are filled from the
 * `display_name` of the member that the generated card was dealt. The per-card
 * keys (`<card kind>.label` / `.description`) stay as a fallback for one
 * release. A reader gets null while the texts load.
 */

import { isBaseModNamespace } from "$lib/utils/baseMod";
import { ValueMap } from "$lib/generated/schemas";
import type { FormatParams } from "$lib/i18n/messageFormat";
import { storeCardDefs, type KindDef } from "$stores/cardDefs.svelte";
import { storeModGlossary } from "$stores/modGlossary.svelte";
import { storeModTexts } from "$stores/modTexts.svelte";
import type { CardValue } from "$stores/game.svelte";

export interface CardDescriptionInfo {
	title: string;
	description: string;
}

const BASE_COLORS = ["red", "blue", "green", "yellow"];
const REPRESENTATIVE_COLOR = "red";
const BASE_KIND_PREFIX = "uni:";
const LABEL_SUFFIX = ".label";
const DESCRIPTION_SUFFIX = ".description";

const SLUG_BY_VALUE: Partial<Record<CardValue, string>> = {
	skip: "skip",
	reverse: "reverse",
	"+2": "draw2",
	jolly: "wild",
	jolly_draw4: "wild_draw4"
};

const VALUE_BY_SLUG: Record<string, CardValue> = {
	draw2: "+2",
	wild: "jolly",
	wild_draw4: "jolly_draw4"
};

const COLORLESS_SLUGS = new Set(["wild", "wild_draw4"]);

type TextPart = "label" | "description";

/** The base kind that carries the texts of a card value; the texts do not depend on the colour. */
function representativeKind(value: CardValue): string {
	return cardKind(REPRESENTATIVE_COLOR, value);
}

/** The full frozen kind id of a card, such as `uni:red_draw2` or `uni:wild`. */
function cardKind(type: string, value: CardValue): string {
	const slug = SLUG_BY_VALUE[value] ?? String(value);
	return COLORLESS_SLUGS.has(slug)
		? `${BASE_KIND_PREFIX}${slug}`
		: `${BASE_KIND_PREFIX}${type}_${slug}`;
}

/** The local part of a member id, used when the member has no readable name. */
function localMemberId(memberId: string): string {
	const separator = memberId.indexOf(":");
	return separator === -1 ? memberId : memberId.slice(separator + 1);
}

/**
 * The reader's word for a member. A member without a `display_name`, or one
 * whose text did not arrive, falls back to its local id (`red`, `5`).
 */
function memberWord(memberId: string): string {
	const displayName = storeCardDefs.lookupMember(memberId)?.display_name;
	if (displayName) {
		const text = storeModTexts.resolve(displayName, {});
		if (text !== null && text !== displayName) return text;
	}
	return localMemberId(memberId);
}

/** The placeholders of a kind template, keyed by slot name. */
function kindParams(kind: KindDef): FormatParams {
	const params: FormatParams = {};
	for (const [slot, memberId] of Object.entries(kind.slot_members)) {
		params[slot] = memberWord(memberId);
	}
	return params;
}

/** The text of a key, or null while the texts load or the key is absent. */
function textOrNull(key: string | null, params: FormatParams): string | null {
	if (!key) return null;
	const text = storeModTexts.resolve(key, params);
	return text === null || text === key ? null : text;
}

/**
 * The label or description of a card kind. The per-kind key of the `defs`
 * template wins; the per-card key is the fallback. A kind that no listing
 * names never shows its raw key.
 */
function resolveKindText(kindId: string, part: TextPart): string | null {
	const kind = storeCardDefs.lookupByStringId(kindId);
	const params = kind ? kindParams(kind) : {};
	const kindKey = kind ? (part === "label" ? kind.label_key : kind.description_key) : "";
	const fromKind = textOrNull(kindKey, params);
	if (fromKind !== null) return fromKind;
	if (!storeModGlossary.has(kindId)) return null;
	return textOrNull(`${kindId}${part === "label" ? LABEL_SUFFIX : DESCRIPTION_SUFFIX}`, params);
}

export function getCardDescription(value: CardValue): string | null {
	return resolveKindText(representativeKind(value), "description");
}

export function getCardTitle(card: { type: string; value: CardValue }): string | null {
	const title = resolveKindText(cardKind(card.type, card.value), "label");
	if (title !== null) return title;
	if (SLUG_BY_VALUE[card.value] !== undefined) return null;
	const color = card.type.charAt(0).toUpperCase() + card.type.slice(1);
	return `${color} ${card.value}`;
}

export function getCardInfo(card: { type: string; value: CardValue }): CardDescriptionInfo | null {
	const title = getCardTitle(card);
	const description = getCardDescription(card.value);
	return title === null || description === null ? null : { title, description };
}

function baseSlug(localId: string): string {
	for (const color of BASE_COLORS) {
		const prefix = `${color}_`;
		if (localId.startsWith(prefix)) return localId.slice(prefix.length);
	}
	return localId;
}

const KNOWN_VALUES = new Set<string>(ValueMap);

export function cardValueFromKind(kindId: string): CardValue | null {
	const [namespace, localId] = kindId.split(":");
	if (!isBaseModNamespace(namespace) || !localId) return null;
	const slug = baseSlug(localId);
	const value = VALUE_BY_SLUG[slug] ?? slug;
	return KNOWN_VALUES.has(value) ? (value as CardValue) : null;
}

/**
 * The title and the description of a base card kind. The title keeps the
 * colour word that the kind text supplies; copy that conveys the colour
 * separately can drop it.
 */
export function cardInfoByKind(kindId: string): CardDescriptionInfo | null {
	const value = cardValueFromKind(kindId);
	if (!value) return null;
	const title = resolveKindText(kindId, "label");
	const description = resolveKindText(kindId, "description");
	return title === null || description === null ? null : { title, description };
}
