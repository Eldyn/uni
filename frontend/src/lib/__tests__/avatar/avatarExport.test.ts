import { describe, expect, it } from "vitest";
import { PNG } from "pngjs";
import { REGION_COLOURS, encodePng } from "../../../../scripts/avatar-placeholders.mjs";
import { buildAsepriteArgs, checkStrip } from "../../../../scripts/avatar-export.mjs";

/** A fully transparent RGBA buffer for the given pixel size. */
function blankRgba(width: number, height: number): Uint8Array {
	return new Uint8Array(width * height * 4);
}

/** Every channel value appears, so a byte-order or alpha slip cannot hide. */
function patternRgba(width: number, height: number): Uint8Array {
	const rgba = new Uint8Array(width * height * 4);
	for (let index = 0; index < rgba.length; index++) rgba[index] = (index * 37 + 11) & 0xff;
	return rgba;
}

describe("encodePng", () => {
	it("round-trips the RGBA pixels", () => {
		const rgba = patternRgba(5, 3);
		const decoded = PNG.sync.read(encodePng(5, 3, rgba));

		expect([decoded.width, decoded.height]).toEqual([5, 3]);
		expect([...decoded.data]).toEqual([...rgba]);
	});

	it("writes the same bytes for the same pixels", () => {
		const rgba = patternRgba(5, 3);

		expect(encodePng(5, 3, rgba).equals(encodePng(5, 3, rgba))).toBe(true);
	});
});

describe("buildAsepriteArgs", () => {
	it("returns the batch sheet arguments", () => {
		expect(buildAsepriteArgs("art/dot.aseprite", "out/dot.png")).toEqual([
			"-b",
			"art/dot.aseprite",
			"--sheet",
			"out/dot.png",
			"--sheet-type",
			"horizontal"
		]);
	});
});

describe("checkStrip", () => {
	it("accepts a 480x96 png header", () => {
		expect(checkStrip(encodePng(480, 96, blankRgba(480, 96)))).toEqual([]);
	});

	it("reports the actual size for a wrong one", () => {
		const problems = checkStrip(encodePng(96, 96, blankRgba(96, 96)));

		expect(problems).toHaveLength(1);
		expect(problems[0]).toContain("96x96");
	});

	it("reports a non-png buffer", () => {
		const problems = checkStrip(Buffer.from("not a png"));

		expect(problems).toHaveLength(1);
		expect(problems[0].toLowerCase()).toContain("png");
	});
});

describe("REGION_COLOURS", () => {
	it("has black plus six region colours, regions 4-6 in the channels of file two", () => {
		expect(REGION_COLOURS).toHaveLength(7);
		expect(REGION_COLOURS[1]).toEqual([255, 0, 0]);
		expect(REGION_COLOURS[4]).toEqual([255, 0, 0]);
		expect(REGION_COLOURS[5]).toEqual([0, 255, 0]);
		expect(REGION_COLOURS[6]).toEqual([0, 0, 255]);
	});
});
