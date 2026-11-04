/**
 * @file avatarDraft.ts
 * @brief Pure try-on edits on the collection's avatar draft.
 * The collection wears any tapped item on its draft, owned or not; only the
 * owned parts may reach a save. Each `owned` set holds the account's owned
 * item ids plus the starters. Every helper returns a new loadout.
 */

import { getItem } from "$lib/avatar/catalogue";
import { cloneLoadout, SET_BLOCKED_PART_SLOTS, type UnequipSlot } from "$lib/avatar/draftLoadout";
import { defaultItemChoice, fillerSwatchId } from "$lib/avatar/previewLoadout";
import type { AvatarSlot, CatalogueItem, Loadout, SlotChoice } from "$lib/avatar/types";

/**
 * @brief Wears one slot choice, colours included, on a copy of the loadout.
 * A shape choice replaces the shape; a set also clears the part slots it covers.
 */
export function wearChoice(loadout: Loadout, slot: AvatarSlot, choice: SlotChoice): Loadout {
	const next = cloneLoadout(loadout);

	if (slot === "shape") {
		next.shape = choice.item;
		return next;
	}

	if (slot === "set") {
		for (const part of SET_BLOCKED_PART_SLOTS) delete next.slots[part];
	}
	next.slots[slot] = { item: choice.item, colours: [...choice.colours] };
	return next;
}

/** Wears one item on a copy of the draft, whether the account owns it or not. */
export function tryOnLoadout(
	draft: Loadout,
	item: CatalogueItem,
	owned: ReadonlySet<string>
): Loadout {
	const isOwned = owned.has(item.id) || item.starter === true;
	const choice: SlotChoice =
		item.slot === "shape"
			? { item: item.id, colours: [] }
			: defaultItemChoice(item, draft.skin, isOwned);
	return wearChoice(draft, item.slot as AvatarSlot, choice);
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

/**
 * @brief Puts a usable colour back wherever the draft uses a locked swatch.
 * The skin goes back to the saved skin; a region goes back to the saved
 * colour of the same item, else to the item's filler swatch.
 */
export function revertLockedColours(
	draft: Loadout,
	saved: Loadout,
	locked: ReadonlySet<string>
): Loadout {
	const next = cloneLoadout(draft);
	if (locked.has(next.skin)) next.skin = saved.skin;

	for (const [slot, choice] of Object.entries(next.slots)) {
		if (!choice) continue;
		const savedChoice = saved.slots[slot as UnequipSlot];
		const savedColours = savedChoice?.item === choice.item ? savedChoice.colours : [];
		choice.colours = choice.colours.map((colour, index) => {
			if (!locked.has(colour)) return colour;
			const fallback = savedColours[index];
			return fallback && !locked.has(fallback)
				? fallback
				: fillerSwatchId(getItem(choice.item), index);
		});
	}
	return next;
}

/** Whether the draft wears any item the account does not own. */
export function hasTryOn(draft: Loadout, owned: ReadonlySet<string>): boolean {
	if (!owned.has(draft.shape)) return true;
	return Object.values(draft.slots).some((choice) => choice && !owned.has(choice.item));
}
