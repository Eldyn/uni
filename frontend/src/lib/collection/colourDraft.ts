/**
 * @file colourDraft.ts
 * @brief The wardrobe's unsaved colour picks. A pick changes only the draft;
 * Save writes it, Revert drops it. A slot's draft belongs to the item it was
 * made on, so it never tints another item later worn in that slot. Every
 * helper returns a new value and never changes the one it is given.
 */

import { getItem } from "$lib/avatar/catalogue";
import { cloneLoadout, setColour, type UnequipSlot } from "$lib/avatar/draftLoadout";
import { defaultItemChoice } from "$lib/avatar/previewLoadout";
import type { AvatarSlot, Loadout, SlotChoice } from "$lib/avatar/types";

export interface ColourDraft {
	/** The drafted skin swatch, absent while the skin is unchanged. */
	readonly skin?: string;
	/** The drafted colours per slot, each with the item they belong to. */
	readonly slots: Readonly<Partial<Record<UnequipSlot, SlotChoice>>>;
}

export const EMPTY_COLOUR_DRAFT: ColourDraft = { slots: {} };

function sameColours(left: readonly string[], right: readonly string[]): boolean {
	return left.length === right.length && left.every((colour, index) => colour === right[index]);
}

/** The draft entry of a slot when it still matches the worn item. */
function liveEntry(draft: ColourDraft, look: Loadout, slot: UnequipSlot): SlotChoice | undefined {
	const entry = draft.slots[slot];
	return entry && look.slots[slot]?.item === entry.item ? entry : undefined;
}

/** The look with the draft's colours on top. */
export function applyColourDraft(look: Loadout, draft: ColourDraft): Loadout {
	const next = cloneLoadout(look);
	if (draft.skin !== undefined) next.skin = draft.skin;
	for (const slot of Object.keys(draft.slots) as UnequipSlot[]) {
		const entry = liveEntry(draft, look, slot);
		if (entry) next.slots[slot] = { item: entry.item, colours: [...entry.colours] };
	}
	return next;
}

/**
 * @brief Drafts one colour pick on `shown`, the look the player sees.
 * Region 0 of the shape slot is the skin. A slot with no worn item is left alone.
 */
export function draftColour(
	draft: ColourDraft,
	shown: Loadout,
	slot: AvatarSlot,
	region: number,
	swatchId: string
): ColourDraft {
	const tinted = setColour(shown, slot, region, swatchId);
	if (slot === "shape") return { ...draft, skin: tinted.skin };

	const choice = tinted.slots[slot];
	if (!choice) return draft;
	return { ...draft, slots: { ...draft.slots, [slot]: choice } };
}

/** Whether the draft shows any colour that differs from `look`. */
export function isColourDraftDirty(look: Loadout, draft: ColourDraft): boolean {
	if (draft.skin !== undefined && draft.skin !== look.skin) return true;
	return (Object.keys(draft.slots) as UnequipSlot[]).some((slot) => {
		const entry = liveEntry(draft, look, slot);
		const worn = look.slots[slot];
		return entry !== undefined && worn !== undefined && !sameColours(entry.colours, worn.colours);
	});
}

/** The draft without the entries of items no longer worn or equal to `look`. */
export function pruneColourDraft(draft: ColourDraft, look: Loadout): ColourDraft {
	const slots: Partial<Record<UnequipSlot, SlotChoice>> = {};
	for (const slot of Object.keys(draft.slots) as UnequipSlot[]) {
		const entry = liveEntry(draft, look, slot);
		const worn = look.slots[slot];
		if (entry && worn && !sameColours(entry.colours, worn.colours)) slots[slot] = entry;
	}
	const skin = draft.skin !== undefined && draft.skin !== look.skin ? draft.skin : undefined;
	return skin === undefined ? { slots } : { skin, slots };
}

/** The colours an item starts with when equipped, or null for an unknown item. */
export function itemDefaultColours(itemId: string, skinSwatchId: string): string[] | null {
	const item = getItem(itemId);
	return item ? defaultItemChoice(item, skinSwatchId, true).colours : null;
}

/** Drafts the default colours of the item worn in `slot` on `shown`. */
export function resetSlotColours(
	draft: ColourDraft,
	shown: Loadout,
	slot: UnequipSlot
): ColourDraft {
	const worn = shown.slots[slot];
	if (!worn) return draft;
	const colours = itemDefaultColours(worn.item, shown.skin);
	if (colours === null) return draft;
	return { ...draft, slots: { ...draft.slots, [slot]: { item: worn.item, colours } } };
}
