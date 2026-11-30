// The generated Workshop capsule: a pure function of the id and the name.

import { describe, expect, it } from "vitest";
import {
	CAPSULE_COLOURS,
	DITHER_PATTERN_COUNT,
	DITHER_SIZE,
	capsuleInitials,
	capsuleSpec,
	ditherCells
} from "$lib/workshop/workshopThumb";

describe("capsuleSpec", () => {
	it("gives the same spec for the same id and name", () => {
		expect(capsuleSpec("eldyn:cards", "Cards Deluxe")).toEqual(
			capsuleSpec("eldyn:cards", "Cards Deluxe")
		);
	});

	it("changes with the name, so a rename redraws the capsule", () => {
		const seeds = new Set(
			["Cards Deluxe", "Boards", "Bomb Pack", "Dice Pack"].map(
				(name) => capsuleSpec("eldyn:cards", name).seed
			)
		);
		expect(seeds.size).toBe(4);
	});

	it("always picks a known pattern and two different card colours", () => {
		for (const id of ["", "x", "eldyn:cards", "rival:boards", "a:b", "z:z"]) {
			const spec = capsuleSpec(id, id);
			expect(spec.pattern).toBeGreaterThanOrEqual(0);
			expect(spec.pattern).toBeLessThan(DITHER_PATTERN_COUNT);
			expect(CAPSULE_COLOURS).toContain(spec.background);
			expect(CAPSULE_COLOURS).toContain(spec.foreground);
			expect(spec.foreground).not.toBe(spec.background);
		}
	});

	it("spreads ids over several patterns", () => {
		const patterns = new Set(
			Array.from({ length: 64 }, (_, index) => capsuleSpec(`pack:mod${index}`, "x").pattern)
		);
		expect(patterns.size).toBeGreaterThan(3);
	});
});

describe("capsuleInitials", () => {
	it("takes the first letter of the first two words", () => {
		expect(capsuleInitials("a:b", "bomb pack deluxe")).toBe("BP");
		expect(capsuleInitials("a:b", "Arty")).toBe("A");
	});

	it("falls back to the id when the name is blank", () => {
		expect(capsuleInitials("author:pack", "  ")).toBe("P");
		expect(capsuleInitials("", "")).toBe("?");
	});
});

describe("ditherCells", () => {
	it("lights at least one pixel of every tile, inside the tile", () => {
		for (let pattern = 0; pattern < DITHER_PATTERN_COUNT; pattern++) {
			const cells = ditherCells(pattern);
			expect(cells.length).toBeGreaterThan(0);
			for (const [x, y] of cells) {
				expect(x).toBeLessThan(DITHER_SIZE);
				expect(y).toBeLessThan(DITHER_SIZE);
			}
		}
	});
});
