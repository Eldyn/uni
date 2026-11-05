/**
 * @file cosmeticView.svelte.ts
 * @brief The table look the game renders: the only way game components read
 * equipped table cosmetics. Without a provider it mirrors `storeCosmetics`;
 * a preview provides an override view so it can show an item without
 * equipping it.
 */

import { getContext, setContext } from "svelte";
import { COSMETIC_SLOTS, FX_SLOTS, type CosmeticSlot, type FxSlot } from "$lib/avatar/types";
import { storeCosmetics } from "$stores/cosmetics.svelte";

/** The item id per table slot; null is the default look. */
export type TableLook = Record<CosmeticSlot | FxSlot, string | null>;

/** A reactive source of the table look. */
export interface CosmeticView {
	readonly look: TableLook;
}

const TABLE_SLOTS = [...COSMETIC_SLOTS, ...FX_SLOTS] as const;

/** The equipped look. The server never equips fx slots in v1, so they stay null. */
export const storeCosmeticView: CosmeticView = {
	get look(): TableLook {
		return { ...storeCosmetics.slots, fx_draw: null, fx_win: null };
	}
};

/**
 * @brief Layers `override` over `base`, key by key.
 * A key that is `undefined` (or absent) falls through to `base`; an explicit
 * `null` shows the default look for that slot.
 * @param base The view to fall back to.
 * @param override Read on every access, so reactive sources stay tracked.
 */
export function overrideCosmeticView(
	base: CosmeticView,
	override: () => Partial<TableLook>
): CosmeticView {
	return {
		get look(): TableLook {
			const baseLook = base.look;
			const overrideLook = override();
			const look = { ...baseLook };
			for (const slot of TABLE_SLOTS) {
				const value = overrideLook[slot];
				if (value !== undefined) look[slot] = value;
			}
			return look;
		}
	};
}

export const COSMETIC_VIEW_KEY = Symbol("cosmetic-view");

/** @brief Makes `view` the table look for this component's subtree. */
export function provideCosmeticView(view: CosmeticView): void {
	setContext(COSMETIC_VIEW_KEY, view);
}

/** @brief The nearest provided table look, else the equipped one. */
export function useCosmeticView(): CosmeticView {
	return getContext<CosmeticView | undefined>(COSMETIC_VIEW_KEY) ?? storeCosmeticView;
}
