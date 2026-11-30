/**
 * @file skinGallery.ts
 * @brief Pure helpers for the card face skin preview: which faces it shows,
 * in which card colour, under which label, and at which whole pixel scale.
 */

import type { ItemAsset } from "$lib/avatar/types";
import {
	BASE_CARD_FOLDER,
	CARD_VALUE_FACES,
	definedValueFaces,
	type CardValueFace
} from "$lib/cards/skinFaces";

/** The asset of the Default card face: the standard deck, every face. */
export const DEFAULT_CARD_FACE_ASSET: ItemAsset = {
	kind: "still",
	path: BASE_CARD_FOLDER,
	bob: [
		[0, 0],
		[0, 0],
		[0, 0],
		[0, 0],
		[0, 0]
	]
};

/** The art size of one card face, in pixels. */
export const CARD_FACE_PX = { width: 43, height: 60 } as const;

/** The face the preview selects first, when the skin defines it. */
export const FIRST_GALLERY_FACE: CardValueFace = "7";

/** Coloured faces cycle through the four card colours, in this order. */
const SUIT_COLOURS = ["red", "yellow", "green", "blue"] as const;

export type GalleryColour = (typeof SUIT_COLOURS)[number] | "white";

/** The action faces that take a card colour, as a numbered face does. */
const SUIT_POWER_FACES: readonly CardValueFace[] = ["skip", "reverse", "+2"];

/**
 * True for a face drawn white, as an unpainted wild is in a match. A number or
 * an action face takes a suit colour; every other value face is a wild, so a
 * new wild needs no list entry here.
 */
function isWildFace(face: CardValueFace): boolean {
	return !/^\d$/.test(face) && !SUIT_POWER_FACES.includes(face);
}

/** The message key and English fallback of each face that is not a number. */
const FACE_LABELS: Partial<Record<CardValueFace, { key: string; fallback: string }>> = {
	skip: { key: "profile_card_skip", fallback: "Skip" },
	reverse: { key: "profile_card_reverse", fallback: "Reverse" },
	"+2": { key: "profile_card_draw2", fallback: "+2" },
	jolly: { key: "profile_card_jolly", fallback: "Wild" },
	jolly_draw4: { key: "profile_card_draw4", fallback: "+4" },
	bomb: { key: "profile_card_bomb", fallback: "Bomb" }
};

/**
 * The value faces the preview lists. A skin that defines no value face still
 * shows the first face, drawn from the base art under its layers.
 */
export function galleryFaces(asset: ItemAsset): CardValueFace[] {
	const faces = definedValueFaces(asset);
	return faces.length > 0 ? faces : [FIRST_GALLERY_FACE];
}

/** The face selected when the preview opens. */
export function initialGalleryFace(faces: readonly CardValueFace[]): CardValueFace {
	return faces.includes(FIRST_GALLERY_FACE) ? FIRST_GALLERY_FACE : faces[0];
}

/**
 * The card colour a face is drawn in. Wilds are white; every other face
 * takes the next suit colour by its place in the full value list, so a face
 * keeps its colour whichever faces a skin defines.
 */
export function galleryColour(face: CardValueFace): GalleryColour {
	if (isWildFace(face)) return "white";
	return SUIT_COLOURS[CARD_VALUE_FACES.indexOf(face) % SUIT_COLOURS.length];
}

/** The label of a face: the digit of a number, else a message key and its fallback. */
export function galleryLabel(face: CardValueFace): { key: string | null; fallback: string } {
	const label = FACE_LABELS[face];
	return label ?? { key: null, fallback: face };
}

/** The largest whole pixel scale at which a card face fits a box; 1 at minimum. */
export function cardFaceScale(boxWidth: number, boxHeight: number): number {
	const scale = Math.min(boxWidth / CARD_FACE_PX.width, boxHeight / CARD_FACE_PX.height);
	return Number.isFinite(scale) ? Math.max(1, Math.floor(scale)) : 1;
}

/** Empty pixels a shop card keeps from the edge of the area it fits in. */
export const CARD_FIT_MARGIN_PX = 2;

/**
 * The largest whole pixel scale at which a card face fits a box on both axes
 * with the margin kept clear, so a 43:60 card is never cut by a square tile.
 */
export function cardFaceFitScale(boxWidth: number, boxHeight: number): number {
	const width = boxWidth - 2 * CARD_FIT_MARGIN_PX;
	const height = boxHeight - 2 * CARD_FIT_MARGIN_PX;
	return cardFaceScale(width, height);
}

/**
 * A stage shorter than this lists the faces as text chips, not small cards,
 * so the large card keeps at least twice the art size.
 */
export const CARD_ROW_MIN_STAGE_PX = 240;

export type GalleryRowStyle = "cards" | "chips";

/** How the row of faces is drawn on a stage of this height. */
export function galleryRowStyle(stageHeight: number): GalleryRowStyle {
	return stageHeight >= CARD_ROW_MIN_STAGE_PX ? "cards" : "chips";
}

/** A stage this tall or taller draws its thumbnails at twice the art size. */
export const LARGE_THUMB_STAGE_PX = 420;

/** The whole pixel scale of a gallery thumbnail on a stage of this height. */
export function thumbScale(stageHeight: number): number {
	return stageHeight >= LARGE_THUMB_STAGE_PX ? 2 : 1;
}
