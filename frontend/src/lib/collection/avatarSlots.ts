/**
 * @file avatarSlots.ts
 * @brief The avatar slots in wardrobe order with their label keys and strip
 * glyphs, and the slots a wearer may empty.
 */

import type { AvatarSlot } from "$lib/avatar/types";

export interface AvatarSlotDef {
	id: AvatarSlot;
	/** The paraglide key of the slot name. */
	key: string;
	fallback: string;
	/** The pixelarticons glyph of the slot strip button. */
	glyph: string;
}

export const AVATAR_SLOT_DEFS: readonly AvatarSlotDef[] = [
	{ id: "shape", key: "wardrobe_tab_shape", fallback: "Shape", glyph: "shapes" },
	{ id: "eyes", key: "wardrobe_tab_eyes", fallback: "Eyes", glyph: "eye" },
	{ id: "mouth", key: "wardrobe_tab_mouth", fallback: "Mouth", glyph: "smile" },
	{ id: "head_top", key: "wardrobe_tab_hat", fallback: "Hat", glyph: "crown" },
	{ id: "mask", key: "wardrobe_tab_mask", fallback: "Mask", glyph: "sunglasses" },
	{ id: "bodywear", key: "wardrobe_tab_body", fallback: "Body", glyph: "shirt" },
	{ id: "set", key: "wardrobe_tab_set", fallback: "Set", glyph: "human" },
	{ id: "motif", key: "wardrobe_tab_motif", fallback: "Motif", glyph: "spray" }
];

/** Slots a wearer may empty; shape, eyes and mouth always keep a starter. */
export const OPTIONAL_SLOTS: readonly AvatarSlot[] = [
	"head_top",
	"mask",
	"bodywear",
	"set",
	"motif"
];
