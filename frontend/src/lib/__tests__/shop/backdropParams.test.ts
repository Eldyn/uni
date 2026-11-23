import { describe, it, expect } from "vitest";
import {
	backdropGridSize,
	backdropUniforms,
	BACKDROP_MAX_SHADE,
	BACKDROP_GRID_COLUMNS
} from "$lib/shop/backdropParams";
import { HOME_BACKGROUND_BASE_HEX, HOME_BACKGROUND_HINT_HEX } from "$lib/shaders/homePalette";
import homeFragment from "$lib/shaders/rippleQuad.frag.glsl?raw";
import { BACKDROP_FRAGMENT_SOURCE } from "$lib/shop/backdrop.glsl";

describe("backdropGridSize", () => {
	it("uses the home grid of 180 square cells across", () => {
		expect(BACKDROP_GRID_COLUMNS).toBe(180);
		expect(homeFragment).toContain("const float GRID_COLUMNS = 180.0;");
	});

	it("gives a desktop box rows that keep the cells square", () => {
		expect(backdropGridSize(1440, 900)).toEqual({ columns: 180, rows: 113 });
	});

	it("gives a phone portrait box more rows than columns", () => {
		expect(backdropGridSize(390, 844)).toEqual({ columns: 180, rows: 390 });
	});

	it("gives a phone landscape box few rows", () => {
		expect(backdropGridSize(844, 390)).toEqual({ columns: 180, rows: 83 });
	});

	it("never returns an empty grid for a collapsed box", () => {
		expect(backdropGridSize(0, 0)).toEqual({ columns: 180, rows: 1 });
		expect(backdropGridSize(1440, 0)).toEqual({ columns: 180, rows: 1 });
		expect(backdropGridSize(Number.NaN, 900)).toEqual({ columns: 180, rows: 1 });
	});
});

describe("backdropUniforms", () => {
	it("takes both colors from the home palette as raw 0..1 components", () => {
		const { base, hint } = backdropUniforms(0);
		expect(base).toEqual([
			((HOME_BACKGROUND_BASE_HEX >> 16) & 255) / 255,
			((HOME_BACKGROUND_BASE_HEX >> 8) & 255) / 255,
			(HOME_BACKGROUND_BASE_HEX & 255) / 255
		]);
		expect(hint).toEqual([44 / 255, 53 / 255, 77 / 255]);
		expect(HOME_BACKGROUND_HINT_HEX).toBe(0x2c354d);
	});

	it("passes a dim inside the range as the shade", () => {
		expect(backdropUniforms(0.15).shade).toBe(0.15);
		expect(backdropUniforms(0.45).shade).toBe(0.45);
	});

	it("makes a higher dim fainter on the card faces", () => {
		const faceLight = Number(
			BACKDROP_FRAGMENT_SOURCE.match(/const float FACE_LIGHT = ([0-9.]+);/)?.[1]
		);
		const faceShare = (dim: number) => faceLight * (1 - backdropUniforms(dim).shade);
		expect(faceShare(0)).toBeGreaterThan(faceShare(0.15));
		expect(faceShare(0.15)).toBeGreaterThan(faceShare(0.45));
		expect(faceShare(0.45)).toBeGreaterThan(0);
	});

	it("clamps the shade to the maximum dark share", () => {
		expect(backdropUniforms(0.9).shade).toBe(BACKDROP_MAX_SHADE);
		expect(BACKDROP_MAX_SHADE).toBeLessThanOrEqual(0.5);
	});

	it("clamps a negative or invalid dim to no shade", () => {
		expect(backdropUniforms(-1).shade).toBe(0);
		expect(backdropUniforms(Number.NaN).shade).toBe(0);
	});
});
