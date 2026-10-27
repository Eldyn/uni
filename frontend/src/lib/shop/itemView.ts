/**
 * @file itemView.ts
 * @brief Pure helpers for the shop item view preview: which preview modes an
 * item offers, the isolated dummy loadout and the stage viewport.
 */

import { storefrontBase, wearItem } from "$lib/avatar/previewLoadout";
import { FRAME_SIZE } from "$lib/avatar/types";
import type { AvatarSlot, Catalogue, CatalogueItem, Loadout, Socket } from "$lib/avatar/types";
import { shopTypeOf } from "./itemTypes";

export type PreviewMode = "isolated" | "onme" | "poster";

export type StageViewport = { centerX: number; centerY: number; span: number };

/** INFO: the least saturated swatch of the `basic` palette (#8a8a8a). */
export const DUMMY_SKIN_SWATCH = "basic:grey";

const SLOT_SPAN: Partial<Record<AvatarSlot, number>> = {
	eyes: 40,
	mouth: 36,
	head_top: 56,
	mask: 48,
	bodywear: 72,
	motif: 64
};

const SLOT_SOCKET: Partial<Record<AvatarSlot, Socket>> = {
	eyes: "eyes",
	mask: "eyes",
	mouth: "mouth",
	head_top: "head_top",
	bodywear: "body_center",
	motif: "body_center"
};

const WHOLE_FRAME: StageViewport = {
	centerX: FRAME_SIZE / 2,
	centerY: FRAME_SIZE / 2,
	span: FRAME_SIZE
};

export function previewModesFor(item: CatalogueItem): PreviewMode[] {
	const isAvatarPart = shopTypeOf(item) === "avatar" && item.slot !== "set";
	return isAvatarPart ? ["isolated", "onme"] : ["poster"];
}

export function isolatedLoadout(item: CatalogueItem, catalogue: Catalogue): Loadout {
	void catalogue;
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

function defaultSocketFor(slot: AvatarSlot): Socket {
	return SLOT_SOCKET[slot] ?? "body_center";
}

function clampCentre(centre: number, span: number): number {
	return Math.min(Math.max(centre, span / 2), FRAME_SIZE - span / 2);
}

export function isolatedViewport(
	item: CatalogueItem,
	shapeId: string,
	catalogue: Catalogue
): StageViewport {
	if (item.slot === "shape") return WHOLE_FRAME;
	const socket = item.socket ?? defaultSocketFor(item.slot);
	const position = catalogue.shape_sockets[shapeId]?.[socket];
	if (!position) return WHOLE_FRAME;

	const span = SLOT_SPAN[item.slot] ?? FRAME_SIZE;
	return {
		centerX: clampCentre(position[0], span),
		centerY: clampCentre(position[1], span),
		span
	};
}
