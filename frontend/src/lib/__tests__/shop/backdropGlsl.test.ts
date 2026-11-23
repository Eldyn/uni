import { describe, it, expect } from "vitest";
import {
	BACKDROP_DRIFT_STEP_S,
	BACKDROP_FRAGMENT_SOURCE,
	BACKDROP_GLINT_PERIOD_S,
	BACKDROP_GLINT_SWEEP_SHARE
} from "$lib/shop/backdrop.glsl";
import { BACKDROP_STILL_TIME_S } from "$lib/shop/backdropTiming";
import homeFragment from "$lib/shaders/rippleQuad.frag.glsl?raw";
import bayerDither from "$lib/shaders/chunks/bayerDither.glsl?raw";

const source = BACKDROP_FRAGMENT_SOURCE;

describe("backdrop fragment source", () => {
	it("starts with the GLSL ES 3.00 version line", () => {
		expect(source.startsWith("#version 300 es\n")).toBe(true);
	});

	it("declares only the dither uniforms", () => {
		for (const name of ["uTime", "uResolution", "uBase", "uHint", "uShade"]) {
			expect(source).toMatch(new RegExp(`uniform [a-z0-9]+ ${name};`));
		}
		for (const removed of ["uDim", "uPixelSize", "uAccent"]) {
			expect(source).not.toContain(removed);
		}
	});

	it("uses the home Bayer matrix on one canvas pixel per cell", () => {
		expect(source).toContain(bayerDither);
		expect(homeFragment).toContain("bayer4(gl_FragCoord.xy / cellSize) + 0.0001");
		expect(source).toContain("vec2 cell = floor(gl_FragCoord.xy);");
		expect(source).toContain("float threshold = bayer4(cell) + 0.0001;");
	});

	it("draws a pattern of its own, not the home ripples or the old bands", () => {
		for (const homeOnly of ["uCentersX", "uRadii", "smin(", "wobble("]) {
			expect(source).not.toContain(homeOnly);
		}
		expect(source).not.toContain("uv.x + uv.y");
		expect(source).toContain("float roundedBox(vec2 point, vec2 halfSize, float corner)");
		expect(source).toContain("LATTICE_PITCH");
	});

	it("paints exactly one of the two palette colors per cell", () => {
		expect(source).toContain("mix(uBase, uHint, lit)");
		expect(source).not.toContain("mix(uHint, uBase");
		expect(source).not.toMatch(/\*=/);
	});

	it("keeps the field on the base color and adds the hint to features only", () => {
		expect(source).toContain("float face = present * step(cardDistance, -1.0);");
		expect(source).toMatch(/float light = face \* mix\(faceLight, glintLight, glint\);/);
		expect(source).toContain("float lit = step(threshold, clamp(light, 0.0, MAX_HINT_SHARE));");
	});

	it("fades card faces as the dim share rises", () => {
		const faceLight = Number(source.match(/const float FACE_LIGHT = ([0-9.]+);/)?.[1]);
		const faceShare = (dim: number) => faceLight * (1 - dim);
		expect(faceShare(0)).toBeCloseTo(0.5);
		expect(faceShare(0.15)).toBeCloseTo(0.425);
		expect(faceShare(0.45)).toBeCloseTo(0.275);
		expect(faceShare(0)).toBeGreaterThan(faceShare(0.15));
		expect(faceShare(0.15)).toBeGreaterThan(faceShare(0.45));
		expect(source).toContain("float faceLight = FACE_LIGHT * (1.0 - uShade);");
		expect(source).toContain("float glintLight = GLINT_LIGHT * (1.0 - 0.5 * uShade);");
		// INFO: the dim may only fade the features, never the field.
		expect(source).not.toMatch(/float light = [^;]*uShade/);
	});

	it("keeps every cell at most 10 of 16 hint so text stays readable", () => {
		const maxHint = Number(source.match(/const float MAX_HINT_SHARE = ([0-9.]+);/)?.[1]);
		expect(maxHint).toBe(0.625);
		expect(maxHint * 16).toBeLessThanOrEqual(10);
		expect(source).toContain("clamp(light, 0.0, MAX_HINT_SHARE)");
	});

	it("always writes alpha 1.0", () => {
		const writes = source.match(/fragColor\s*=[^;]*;/g) ?? [];
		expect(writes.length).toBeGreaterThan(0);
		for (const write of writes) {
			expect(write).toMatch(/^fragColor = vec4\(.*, 1\.0\);$/);
		}
		expect(source).not.toContain("discard");
	});

	it("drifts the lattice in whole cell steps", () => {
		expect(BACKDROP_DRIFT_STEP_S).toBeGreaterThanOrEqual(1);
		expect(source).toContain("float drift = floor(uTime / DRIFT_STEP_S);");
	});

	it("rests the glint for part of each period", () => {
		expect(BACKDROP_GLINT_SWEEP_SHARE).toBeGreaterThan(0);
		expect(BACKDROP_GLINT_SWEEP_SHARE).toBeLessThan(1);
		expect(source).toContain("step(sweep, 1.0)");
	});

	it("shows no glint in the reduced-motion still frame", () => {
		const phase = (BACKDROP_STILL_TIME_S / BACKDROP_GLINT_PERIOD_S) % 1;
		expect(phase / BACKDROP_GLINT_SWEEP_SHARE).toBeGreaterThan(1);
	});

	it("does not shadow GLSL built-in function names", () => {
		for (const builtin of ["distance", "length", "step", "mix", "clamp"]) {
			expect(source).not.toMatch(new RegExp(`float ${builtin}\\s*=`));
		}
	});

	it("has balanced braces", () => {
		expect(source.split("{").length).toBe(source.split("}").length);
	});
});
