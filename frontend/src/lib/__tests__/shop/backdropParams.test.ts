import { describe, it, expect } from "vitest";
import {
	backdropRenderSize,
	backdropUniforms,
	BACKDROP_MAX_PIXEL_RATIO,
	BACKDROP_MAX_SHADE
} from "$lib/shop/backdropParams";
import { HOME_BACKGROUND_BASE_HEX, HOME_BACKGROUND_HINT_HEX } from "$lib/shaders/homePalette";
import { BACKDROP_FRAGMENT_SOURCE } from "$lib/shop/backdrop.glsl";

describe("backdropRenderSize", () => {
	it("renders one canvas pixel per CSS pixel on a 1x display", () => {
		expect(backdropRenderSize(1440, 900, 1)).toEqual({ width: 1440, height: 900 });
		expect(backdropRenderSize(390, 844)).toEqual({ width: 390, height: 844 });
	});

	it("follows the device pixel ratio up to the cap", () => {
		expect(BACKDROP_MAX_PIXEL_RATIO).toBe(1.5);
		expect(backdropRenderSize(1440, 900, 1.5)).toEqual({ width: 2160, height: 1350 });
	});

	it("never explodes on a huge DPR", () => {
		expect(backdropRenderSize(1440, 900, 2)).toEqual({ width: 2160, height: 1350 });
		expect(backdropRenderSize(1440, 900, 4)).toEqual({ width: 2160, height: 1350 });
	});

	it("never renders below CSS pixels", () => {
		expect(backdropRenderSize(1440, 900, 0.5)).toEqual({ width: 1440, height: 900 });
	});

	it("treats a missing or invalid ratio as 1", () => {
		expect(backdropRenderSize(1440, 900, Number.NaN)).toEqual({ width: 1440, height: 900 });
	});

	it("never returns an empty backing store for a collapsed box", () => {
		expect(backdropRenderSize(0, 0, 2)).toEqual({ width: 1, height: 1 });
		expect(backdropRenderSize(1440, 0, 2)).toEqual({ width: 1, height: 1 });
		expect(backdropRenderSize(Number.NaN, 900, 2)).toEqual({ width: 1, height: 1 });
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

	it("fades only the motion trail as the dim share rises", () => {
		const maxTrail = Number(
			BACKDROP_FRAGMENT_SOURCE.match(/const float MAX_TRAIL_SHARE = ([0-9.]+);/)?.[1]
		);
		const trailShare = (dim: number) => maxTrail * (1 - backdropUniforms(dim).shade);
		expect(trailShare(0)).toBeGreaterThan(trailShare(0.15));
		expect(trailShare(0.15)).toBeGreaterThan(trailShare(0.45));
		expect(trailShare(0.45)).toBeGreaterThan(0);
		expect(BACKDROP_FRAGMENT_SOURCE).toContain("trailShare * (1.0 - uShade)");
		expect(BACKDROP_FRAGMENT_SOURCE).not.toMatch(/solidHint\s*\*\s*\(1\.0 - uShade\)/);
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
