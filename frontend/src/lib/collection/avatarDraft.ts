/**
 * @file avatarDraft.ts
 * @brief Pure try-on edits on the collection's avatar draft.
 * The collection wears any tapped item on its draft, owned or not; only the
 * owned parts may reach a save. Each `owned` set holds the account's owned
 * item ids plus the starters. Every helper returns a new loadout.
 */

import { cloneLoadout, SET_BLOCKED_PART_SLOTS, type UnequipSlot } from "$lib/avatar/draftLoadout";
import { defaultItemChoice } from "$lib/avatar/previewLoadout";
import type { CatalogueItem, Loadout } from "$lib/avatar/types";

/** Wears one item on a copy of the draft, whether the account owns it or not. */
export function tryOnLoadout(
	draft: Loadout,
	item: CatalogueItem,
	owned: ReadonlySet<string>
): Loadout {
	const next = cloneLoadout(draft);

	if (item.slot === "shape") {
		next.shape = item.id;
		return next;
	}

	if (item.slot === "set") {
		for (const slot of SET_BLOCKED_PART_SLOTS) delete next.slots[slot];
	}
	const isOwned = owned.has(item.id) || item.starter === true;
	next.slots[item.slot as UnequipSlot] = defaultItemChoice(item, next.skin, isOwned);
	return next;
}

/**
 * @brief Puts the saved part back in every slot whose item is not owned.
 * An unowned set also brings back the saved parts it cleared. The skin and
 * the colours of owned parts stay as drafted.
 */
export function revertUnowned(draft: Loadout, saved: Loadout, owned: ReadonlySet<string>): Loadout {
	const next = cloneLoadout(draft);
	const fallback = cloneLoadout(saved);

	if (!owned.has(next.shape)) next.shape = fallback.shape;

	const revertSlot = (slot: UnequipSlot): void => {
		const kept = fallback.slots[slot];
		if (kept) next.slots[slot] = kept;
		else delete next.slots[slot];
	};

	const setChoice = next.slots.set;
	if (setChoice && !owned.has(setChoice.item)) {
		revertSlot("set");
		for (const slot of SET_BLOCKED_PART_SLOTS) revertSlot(slot);
	}

	for (const [slot, choice] of Object.entries(next.slots)) {
		if (choice && !owned.has(choice.item)) revertSlot(slot as UnequipSlot);
	}
	return next;
}

/** Whether the draft wears any item the account does not own. */
export function hasTryOn(draft: Loadout, owned: ReadonlySet<string>): boolean {
	if (!owned.has(draft.shape)) return true;
	return Object.values(draft.slots).some((choice) => choice && !owned.has(choice.item));
}
