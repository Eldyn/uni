/**
 * @file deckColours.ts
 * @brief The per-colour view of a deck's card counts.
 *
 * The server expands one authored card entry into one kind id per colour
 * (`uni:red_1`, `uni:blue_draw2`, ...; `identifier_format` in
 * `mods/uni/kinds/*.json`). The editor reads those ids back into a face and a
 * colour so it can show "two 1s per colour" as one row, and the explicit
 * per-colour list as grouped columns. A kind id the parser does not know stays
 * in the `other` group with no face, so a modded card is never hidden.
 */

import type { CardValueFace } from "$lib/cards/skinFaces";

export const DECK_SUIT_COLOURS = ["red", "yellow", "green", "blue"] as const;
export type DeckSuitColour = (typeof DECK_SUIT_COLOURS)[number];
export type DeckColourGroup = DeckSuitColour | "wild" | "other";

/** The group order the editor shows. */
export const DECK_COLOUR_GROUPS: readonly DeckColourGroup[] = [
	...DECK_SUIT_COLOURS,
	"wild",
	"other"
];

export interface DeckCardKind {
	/** The full kind id, the key of the counts map. */
	kind: string;
	group: DeckColourGroup;
	/** The colour the face is tinted in; null for a wild or unknown card. */
	colour: DeckSuitColour | null;
	/** The base-art face; null when the id names no known face. */
	face: CardValueFace | null;
}

const VALUE_FACES: Record<string, CardValueFace> = {
	"0": "0",
	"1": "1",
	"2": "2",
	"3": "3",
	"4": "4",
	"5": "5",
	"6": "6",
	"7": "7",
	"8": "8",
	"9": "9",
	skip: "skip",
	reverse: "reverse",
	draw2: "+2"
};

const WILD_FACES: Record<string, CardValueFace> = {
	wild: "jolly",
	wild_draw4: "jolly_draw4"
};

/** The face order, so rows read 0-9, actions, then wilds. */
const FACE_ORDER: readonly CardValueFace[] = [
	"0",
	"1",
	"2",
	"3",
	"4",
	"5",
	"6",
	"7",
	"8",
	"9",
	"skip",
	"reverse",
	"+2",
	"jolly",
	"jolly_draw4"
];

function isSuitColour(value: string): value is DeckSuitColour {
	return (DECK_SUIT_COLOURS as readonly string[]).includes(value);
}

/** Reads one kind id into its colour group and face. */
export function parseCardKind(kind: string): DeckCardKind {
	const separator = kind.indexOf(":");
	const local = separator >= 0 ? kind.slice(separator + 1) : kind;
	if (local in WILD_FACES) {
		return { kind, group: "wild", colour: null, face: WILD_FACES[local] };
	}
	const underscore = local.indexOf("_");
	if (underscore > 0) {
		const colour = local.slice(0, underscore);
		const value = local.slice(underscore + 1);
		if (isSuitColour(colour) && value in VALUE_FACES) {
			return { kind, group: colour, colour, face: VALUE_FACES[value] };
		}
	}
	return { kind, group: "other", colour: null, face: null };
}

function faceRank(face: CardValueFace | null): number {
	return face === null ? FACE_ORDER.length : FACE_ORDER.indexOf(face);
}

/** The kinds per colour group, in face order; empty groups are dropped. */
export function groupKindsByColour(
	kinds: readonly string[]
): { group: DeckColourGroup; cards: DeckCardKind[] }[] {
	const parsed = kinds.map(parseCardKind);
	return DECK_COLOUR_GROUPS.map((group) => ({
		group,
		cards: parsed
			.filter((card) => card.group === group)
			.sort(
				(left, right) =>
					faceRank(left.face) - faceRank(right.face) || left.kind.localeCompare(right.kind)
			)
	})).filter((entry) => entry.cards.length > 0);
}

export interface DeckFaceRow {
	face: CardValueFace;
	/** One kind per colour that has this face, in suit order. */
	kinds: DeckCardKind[];
	/** True for a wild face: its count is a total, not per colour. */
	wild: boolean;
}

/**
 * One row per face for the "N per colour" view. Wild faces get a row of
 * their own; kinds with no known face are left to the granular view.
 */
export function faceRows(kinds: readonly string[]): DeckFaceRow[] {
	const byFace = new Map<CardValueFace, DeckCardKind[]>();
	for (const card of kinds.map(parseCardKind)) {
		if (card.face === null) continue;
		const list = byFace.get(card.face) ?? [];
		list.push(card);
		byFace.set(card.face, list);
	}
	return [...byFace.entries()]
		.sort(([left], [right]) => faceRank(left) - faceRank(right))
		.map(([face, list]) => ({
			face,
			wild: list.every((card) => card.group === "wild"),
			kinds: list.sort(
				(left, right) =>
					DECK_COLOUR_GROUPS.indexOf(left.group) - DECK_COLOUR_GROUPS.indexOf(right.group)
			)
		}));
}

/** The shared count of a face row, or null when the colours differ. */
export function rowCount(row: DeckFaceRow, cards: Record<string, number>): number | null {
	const counts = row.kinds.map((card) => cards[card.kind] ?? 0);
	if (counts.length === 0) return 0;
	return counts.every((count) => count === counts[0]) ? counts[0] : null;
}

/** Sets every colour of a face row to one count (never below zero). */
export function setRowCount(
	row: DeckFaceRow,
	cards: Record<string, number>,
	count: number
): Record<string, number> {
	const value = Math.max(0, Math.floor(count));
	const next = { ...cards };
	for (const card of row.kinds) next[card.kind] = value;
	return next;
}

/** The setting the editor always shows first. */
export function isStartingHandSetting(key: string): boolean {
	return key.endsWith(":starting_cards") || key === "starting_cards";
}

/** Settings with the starting hand first, then by key. */
export function orderSettingDecls<T extends { key: string }>(decls: readonly T[]): T[] {
	return [...decls].sort(
		(left, right) =>
			Number(isStartingHandSetting(right.key)) - Number(isStartingHandSetting(left.key)) ||
			left.key.localeCompare(right.key)
	);
}

/** Slider bounds for a declaration that may omit them. */
export function settingBounds(decl: { default: number; min?: number; max?: number }): {
	min: number;
	max: number;
} {
	const min = decl.min ?? 0;
	const max = decl.max ?? Math.max(min + 1, decl.default * 2, 10);
	return { min, max: Math.max(min, max) };
}
