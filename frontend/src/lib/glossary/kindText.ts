/**
 * @file kindText.ts
 * @brief The member words that fill the placeholders of per-kind card texts.
 *
 * A kind template declares its text keys and the slots its id names
 * (`{color}`, `{value}`). The word for a slot is the `defs` member that the
 * generated card was dealt: its `display_name` through the mod text layer, or
 * the local id when the member has no readable name. The card descriptions and
 * the glossary tooltips share this, so both render a per-kind key the same way.
 */

import type { FormatParams } from "$lib/i18n/messageFormat";
import type { KindDef } from "$stores/cardDefs.svelte";
import { storeCardDefs } from "$stores/cardDefs.svelte";
import { storeModTexts } from "$stores/modTexts.svelte";

/** The local part of a member id, used when the member has no readable name. */
export function localMemberId(memberId: string): string {
	const separator = memberId.indexOf(":");
	return separator === -1 ? memberId : memberId.slice(separator + 1);
}

/**
 * The reader's word for a member. A member without a `display_name`, or one
 * whose text did not arrive, falls back to its local id (`red`, `5`).
 */
export function memberWord(memberId: string): string {
	const displayName = storeCardDefs.lookupMember(memberId)?.display_name;
	if (displayName) {
		const text = storeModTexts.resolve(displayName, {});
		if (text !== null && text !== displayName) return text;
	}
	return localMemberId(memberId);
}

/**
 * The placeholders of a kind template, keyed by slot name; empty without a
 * kind def. Takes the def so a caller that already looked it up pays no
 * second lookup.
 */
export function kindParams(kind: KindDef | undefined): FormatParams {
	const params: FormatParams = {};
	for (const [slot, memberId] of Object.entries(kind?.slot_members ?? {})) {
		params[slot] = memberWord(memberId);
	}
	return params;
}

/** The text of a key, or null while the texts load or the key is absent. */
export function textOrNull(key: string | null, params: FormatParams): string | null {
	if (!key) return null;
	const text = storeModTexts.resolve(key, params);
	return text === null || text === key ? null : text;
}
