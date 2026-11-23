/**
 * @file itemView.ts
 * @brief Pure helpers for the shop item view preview: which preview modes an
 * item offers, the isolated dummy loadout and the stage viewport.
 */

import type { ArtBounds } from "$lib/avatar/artBounds";
import { storefrontBase, wearItem } from "$lib/avatar/previewLoadout";
import { FRAME_SIZE, isCosmeticSlot } from "$lib/avatar/types";
import type { Catalogue, CatalogueItem, Loadout } from "$lib/avatar/types";
import { shopTypeOf } from "./itemTypes";

export type PreviewMode = "isolated" | "onme" | "game" | "poster";

/** A collection tile's icon mode: the item alone or worn by the viewer. */
export type TileIconMode = "item" | "avatar";

export type StageViewport = { centerX: number; centerY: number; span: number };

/** INFO: the least saturated swatch of the `basic` palette (#8a8a8a). */
export const DUMMY_SKIN_SWATCH = "basic:grey";

/** Empty pixels kept around the art on each side of the isolated view. */
export const ART_MARGIN = 4;

/** The smallest isolated span, so a tiny part is not blown up past readability. */
export const MIN_SPAN = 32;

export const WHOLE_FRAME: StageViewport = {
	centerX: FRAME_SIZE / 2,
	centerY: FRAME_SIZE / 2,
	span: FRAME_SIZE
};

/**
 * The preview modes an item offers. A table cosmetic offers the game first,
 * but only while the game preview can run; else its art is its only mode.
 */
export function previewModesFor(item: CatalogueItem, gameAvailable: boolean): PreviewMode[] {
	if (isCosmeticSlot(item.slot)) return gameAvailable ? ["game", "poster"] : ["poster"];
	const isAvatarPart = shopTypeOf(item) === "avatar" && item.slot !== "set";
	return isAvatarPart ? ["isolated", "onme"] : ["poster"];
}

/**
 * The mode a view opens on: the game for a table cosmetic while the game
 * preview can run, else its art; the first mode for anything else.
 */
export function defaultPreviewMode(modes: PreviewMode[], gameAvailable: boolean): PreviewMode {
	const first = modes[0] ?? "poster";
	if (first !== "game" || gameAvailable) return first;
	return modes.find((mode) => mode !== "game") ?? "poster";
}

/**
 * Every mode the item view may offer. A table cosmetic keeps both its game
 * and its art on the picker even while the game preview cannot run: the stage
 * falls back to the poster, and availability only picks the opening mode. A
 * set and a rule set have one mode only.
 */
export function offeredPreviewModes(item: CatalogueItem): PreviewMode[] {
	return previewModesFor(item, true);
}

/** The mode of a still thumbnail (a tile or a row): never the live game. */
export function stillPreviewMode(item: CatalogueItem): PreviewMode {
	return defaultPreviewMode(previewModesFor(item, false), false);
}

/**
 * The mode of a collection tile's icon: Item shows the item alone, Avatar the
 * item worn by the viewer. A set or a table cosmetic has no worn form, so it
 * keeps its poster in both modes.
 */
export function tilePreviewMode(item: CatalogueItem, mode: TileIconMode): PreviewMode {
	if (mode === "avatar" && previewModesFor(item, false).includes("onme")) return "onme";
	return stillPreviewMode(item);
}

/**
 * True when the item view stage is 4:3 rather than square: a table
 * cosmetic keeps one shape in its Game and Art modes, so the toggle never
 * moves the layout.
 */
export function hasWideStage(item: CatalogueItem): boolean {
	return isCosmeticSlot(item.slot);
}

// INFO: `catalogue` stays in the signature so a later dummy can depend on
// catalogue data (for example a per-shape grey) without changing callers.
export function isolatedLoadout(item: CatalogueItem, _catalogue: Catalogue): Loadout {
	const base = storefrontBase(null);
	const dummy: Loadout = { shape: base.shape, skin: DUMMY_SKIN_SWATCH, slots: {} };
	return wearItem(dummy, item, false);
}

/** The whole pixel scale at which the viewport span fills the stage; 1 at minimum. */
export function isolatedPixelScale(stageWidth: number, span: number): number {
	if (!Number.isFinite(stageWidth) || !Number.isFinite(span) || stageWidth <= 0 || span <= 0) {
		return 1;
	}
	return Math.max(1, Math.floor(stageWidth / span));
}

function clampCentre(centre: number, span: number): number {
	return Math.min(Math.max(centre, span / 2), FRAME_SIZE - span / 2);
}

/**
 * The square of the frame the isolated stage zooms on: the item's real art
 * box (see `itemArtBounds`) plus a margin. A body item, or art whose box is
 * not known, shows the whole frame.
 */
export function isolatedViewport(item: CatalogueItem, bounds: ArtBounds | null): StageViewport {
	if (item.slot === "shape" || !bounds) return WHOLE_FRAME;

	const artSpan = Math.max(bounds.right - bounds.left, bounds.bottom - bounds.top);
	const span = Math.min(FRAME_SIZE, Math.max(MIN_SPAN, artSpan + 2 * ART_MARGIN));
	return {
		centerX: clampCentre((bounds.left + bounds.right) / 2, span),
		centerY: clampCentre((bounds.top + bounds.bottom) / 2, span),
		span
	};
}
