import { describe, it, expect } from "vitest";
import {
	backdropRenderSize,
	backdropUniforms,
	BACKDROP_MAX_PIXEL_RATIO,
	BACKDROP_MAX_SHADE,
	BACKDROP_RENDER_SCALE
} from "$lib/shop/backdropParams";
import {
	HOME_BACKGROUND_BASE_HEX,
	HOME_BACKGROUND_HINT_HEX,
	HOME_BACKGROUND_MID_HEX,
	hexToRgb01
} from "$lib/shaders/homePalette";
import { BACKDROP_FRAGMENT_SOURCE } from "$lib/shop/backdrop.glsl";

describe("backdropRenderSize", () => {
	it("renders at 0.6 of the CSS size on a 1x display", () => {
		expect(BACKDROP_RENDER_SCALE).toBe(0.6);
		expect(backdropRenderSize(1440, 900, 1)).toEqual({ width: 864, height: 540 });
		expect(backdropRenderSize(390, 844)).toEqual({ width: 234, height: 506 });
	});

	it("caps the DPR at 1 so a retina screen adds no pixels", () => {
		expect(BACKDROP_MAX_PIXEL_RATIO).toBe(1);
		expect(backdropRenderSize(1440, 900, 2)).toEqual({ width: 864, height: 540 });
		expect(backdropRenderSize(1440, 900, 4)).toEqual({ width: 864, height: 540 });
	});

	it("lets a sub-1 DPR lower the scale further", () => {
		expect(backdropRenderSize(1440, 900, 0.5)).toEqual({ width: 432, height: 270 });
	});

	it("treats a missing or invalid ratio as 1", () => {
		expect(backdropRenderSize(1440, 900, Number.NaN)).toEqual({ width: 864, height: 540 });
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
		expect(backdropUniforms(0).mid).toEqual([
			((HOME_BACKGROUND_MID_HEX >> 16) & 255) / 255,
			((HOME_BACKGROUND_MID_HEX >> 8) & 255) / 255,
			(HOME_BACKGROUND_MID_HEX & 255) / 255
		]);
		expect(HOME_BACKGROUND_MID_HEX).toBe(0x1c2335);
	});

	it("passes a dim inside the range as the shade", () => {
		expect(backdropUniforms(0.15).shade).toBe(0.15);
		expect(backdropUniforms(0.45).shade).toBe(0.45);
	});

	it("fades the field lines and glow, never the solid cards", () => {
		expect(BACKDROP_FRAGMENT_SOURCE).toContain(
			"fieldLineShare(pixel) * (1.0 - opaqueCovered) * (1.0 - uShade)"
		);
		expect(BACKDROP_FRAGMENT_SOURCE).toContain("uHoleGlowStrength * (1.0 - 0.35 * uShade)");
		expect(BACKDROP_FRAGMENT_SOURCE).not.toMatch(/solidHint\s*\*\s*\(1\.0 - uShade\)/);
		expect(backdropUniforms(0.45).shade).toBeGreaterThan(backdropUniforms(0.15).shade);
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

describe("backdropUniforms under the light scheme", () => {
	it("returns the light palette", () => {
		const light = backdropUniforms(0, "light");
		expect(light.base).toEqual(hexToRgb01(0xf4f2ec));
		expect(light.mid).toEqual(hexToRgb01(0xe9e6dc));
		// The drawn ink is the faded hint, so copy over a ripple stays readable.
		expect(light.hint).toEqual(hexToRgb01(0xd6e5ec));
	});

	it("keeps the dark uniform values equal to the ones before the scheme argument", () => {
		expect(backdropUniforms(0.2)).toEqual(backdropUniforms(0.2, "dark"));
		expect(backdropUniforms(0.2, "dark").base).toEqual(hexToRgb01(0x16171d));
	});

	it("lifts the field so a light page does not sit around a dark void", () => {
		const dark = backdropUniforms(0, "dark").base;
		const light = backdropUniforms(0, "light").base;
		const sum = (rgb: [number, number, number]) => rgb[0] + rgb[1] + rgb[2];
		expect(sum(light)).toBeGreaterThan(sum(dark) * 5);
	});
});
