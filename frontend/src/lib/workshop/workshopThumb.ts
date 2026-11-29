/**
 * @file workshopThumb.ts
 * @brief The generated capsule for a Workshop mod that ships no capsule art.
 *
 * The output is a pure function of the mod id and the name, so every client
 * draws the same picture: a dither pattern in two card colours, a card
 * silhouette, and the first one or two initials of the name. The colours are
 * CSS tokens, so the picture follows the theme.
 */

export const CAPSULE_WIDTH = 160;
export const CAPSULE_HEIGHT = 90;

export const CAPSULE_COLOURS = ["--redCard", "--yellowCard", "--greenCard", "--blueCard"] as const;

/** Side of one dither tile in capsule pixels. */
export const DITHER_SIZE = 4;

/** Eight 4 x 4 dither tiles; `#` is a lit pixel. Rows are top to bottom. */
const DITHER_TILES: readonly string[] = [
	"#.#." + ".#.#" + "#.#." + ".#.#",
	"####" + "...." + "####" + "....",
	"#.#." + "#.#." + "#.#." + "#.#.",
	"#..." + ".#.." + "..#." + "...#",
	"#..." + "...." + "..#." + "....",
	"##.." + "##.." + "..##" + "..##",
	".#.." + "###." + ".#.." + "....",
	"#..." + "...." + "...." + "...."
];

export const DITHER_PATTERN_COUNT = DITHER_TILES.length;

export interface CapsuleSpec {
	/** Index of the dither tile, 0 to DITHER_PATTERN_COUNT - 1. */
	pattern: number;
	/** The CSS custom property of the background colour. */
	background: (typeof CAPSULE_COLOURS)[number];
	/** The CSS custom property of the dither and card colour. */
	foreground: (typeof CAPSULE_COLOURS)[number];
	/** One or two upper-case letters drawn on the card. */
	initials: string;
	/** The seed, for a stable element id. */
	seed: number;
}

/** FNV-1a over the UTF-16 code units; stable across sessions. */
export function hashSeed(text: string): number {
	let hash = 0x811c9dc5;
	for (let index = 0; index < text.length; index++) {
		hash ^= text.charCodeAt(index);
		hash = Math.imul(hash, 0x01000193) >>> 0;
	}
	return hash >>> 0;
}

/** The first letters of the first two words; the id's local part as fallback. */
export function capsuleInitials(modId: string, name: string): string {
	const words = name
		.trim()
		.split(/\s+/)
		.filter((word) => word !== "");
	const source = words.length > 0 ? words : [modId.slice(modId.indexOf(":") + 1) || modId];
	const letters = source
		.slice(0, 2)
		.map((word) => Array.from(word)[0] ?? "")
		.join("");
	return letters.toUpperCase() || "?";
}

/** The capsule of one mod. The same id and name always give the same spec. */
export function capsuleSpec(modId: string, name: string): CapsuleSpec {
	const seed = hashSeed(`${modId}\u0000${name}`);
	const background = (seed >>> 3) % CAPSULE_COLOURS.length;
	// INFO: the offset 1..3 keeps the foreground off the background colour.
	const foreground =
		(background + 1 + ((seed >>> 7) % (CAPSULE_COLOURS.length - 1))) % CAPSULE_COLOURS.length;
	return {
		pattern: seed % DITHER_PATTERN_COUNT,
		background: CAPSULE_COLOURS[background],
		foreground: CAPSULE_COLOURS[foreground],
		initials: capsuleInitials(modId, name),
		seed
	};
}

/** The lit pixels of one dither tile as `[x, y]` pairs. */
export function ditherCells(pattern: number): [number, number][] {
	const tile =
		DITHER_TILES[((pattern % DITHER_PATTERN_COUNT) + DITHER_PATTERN_COUNT) % DITHER_PATTERN_COUNT];
	const cells: [number, number][] = [];
	for (let index = 0; index < tile.length; index++) {
		if (tile[index] === "#") cells.push([index % DITHER_SIZE, Math.floor(index / DITHER_SIZE)]);
	}
	return cells;
}
