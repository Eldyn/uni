// The Workshop pixel thumbnail: stable per id, mirrored, never empty.

import { describe, expect, it } from "vitest";
import { THUMB_COLOURS, THUMB_SIZE, hashModId, workshopThumb } from "$lib/workshop/workshopThumb";

describe("workshopThumb", () => {
	it("draws the same sprite for the same id", () => {
		expect(workshopThumb("eldyn:cards")).toEqual(workshopThumb("eldyn:cards"));
		expect(hashModId("eldyn:cards")).not.toBe(hashModId("rival:boards"));
	});

	it("mirrors every row", () => {
		for (const id of ["eldyn:cards", "rival:boards", "a", ""]) {
			const { cells } = workshopThumb(id);
			expect(cells).toHaveLength(THUMB_SIZE * THUMB_SIZE);
			for (let row = 0; row < THUMB_SIZE; row++) {
				const line = cells.slice(row * THUMB_SIZE, (row + 1) * THUMB_SIZE);
				expect(line).toEqual([...line].reverse());
			}
		}
	});

	it("lights at least one pixel and picks a card colour", () => {
		for (const id of ["", "x", "eldyn:cards"]) {
			const thumb = workshopThumb(id);
			expect(thumb.cells.some(Boolean)).toBe(true);
			expect(THUMB_COLOURS).toContain(thumb.colour);
		}
	});
});
