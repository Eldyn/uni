/**
 * @file workshopThumb.ts
 * @brief A pixel thumbnail for a Workshop mod that has no art.
 *
 * The list rows carry no image, so each card draws a mirrored 5x5 pixel
 * sprite hashed from the mod id: the same id always draws the same sprite,
 * and two ids rarely match. The colour is one of the four card colours.
 */

export const THUMB_SIZE = 5;

export const THUMB_COLOURS = ["--redCard", "--yellowCard", "--greenCard", "--blueCard"] as const;

export interface WorkshopThumb {
	/** Row-major, THUMB_SIZE x THUMB_SIZE; true is a lit pixel. */
	cells: boolean[];
	/** The CSS custom property of the sprite colour. */
	colour: (typeof THUMB_COLOURS)[number];
}

/** FNV-1a over the UTF-16 code units; stable across sessions. */
export function hashModId(id: string): number {
	let hash = 0x811c9dc5;
	for (let index = 0; index < id.length; index++) {
		hash ^= id.charCodeAt(index);
		hash = Math.imul(hash, 0x01000193) >>> 0;
	}
	return hash >>> 0;
}

/** The mirrored sprite of one mod id. */
export function workshopThumb(id: string): WorkshopThumb {
	const hash = hashModId(id);
	const half = Math.ceil(THUMB_SIZE / 2);
	const cells: boolean[] = new Array(THUMB_SIZE * THUMB_SIZE).fill(false);
	let lit = 0;
	for (let row = 0; row < THUMB_SIZE; row++) {
		for (let column = 0; column < half; column++) {
			const on = ((hash >>> (row * half + column)) & 1) === 1;
			cells[row * THUMB_SIZE + column] = on;
			cells[row * THUMB_SIZE + (THUMB_SIZE - 1 - column)] = on;
			if (on) lit++;
		}
	}
	// INFO: an empty sprite reads as a broken image; light the centre.
	if (lit === 0) cells[Math.floor((THUMB_SIZE * THUMB_SIZE) / 2)] = true;
	return { cells, colour: THUMB_COLOURS[(hash >>> 28) % THUMB_COLOURS.length] };
}
