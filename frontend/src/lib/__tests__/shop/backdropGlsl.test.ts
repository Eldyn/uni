import { describe, it, expect } from "vitest";
import { BACKDROP_FRAGMENT_SOURCE } from "$lib/shop/backdrop.glsl";
import { BACKDROP_CARD_COUNT, backdropCardPoses } from "$lib/shop/backdropCards";
import { BACKDROP_MAX_FPS, BACKDROP_STILL_TIME_S } from "$lib/shop/backdropTiming";
import homeFragment from "$lib/shaders/rippleQuad.frag.glsl?raw";
import bayerDither from "$lib/shaders/chunks/bayerDither.glsl?raw";

const source = BACKDROP_FRAGMENT_SOURCE;

describe("backdrop fragment source", () => {
	it("starts with the GLSL ES 3.00 version line", () => {
		expect(source.startsWith("#version 300 es\n")).toBe(true);
	});

	it("declares the palette, card pose and card back uniforms", () => {
		for (const name of ["uBase", "uHint", "uShade", "uCardBack", "uHasCardBack"]) {
			expect(source).toMatch(new RegExp(`uniform (vec[234]|float|sampler2D) ${name};`));
		}
		for (const name of ["uCards", "uCardMotion", "uCardSize"]) {
			expect(source).toMatch(new RegExp(`${name}\\[CARD_COUNT\\];`));
		}
		for (const removed of ["uDim", "uPixelSize", "uAccent", "uResolution", "uTime"]) {
			expect(source).not.toContain(removed);
		}
	});

	it("draws the same number of cards the layout computes", () => {
		expect(BACKDROP_CARD_COUNT).toBe(11);
		expect(source).toContain(`const int CARD_COUNT = ${BACKDROP_CARD_COUNT};`);
	});

	it("uses the home Bayer matrix on the full-resolution pixel grid", () => {
		expect(source).toContain(bayerDither);
		expect(homeFragment).toContain("bayer4(gl_FragCoord.xy / cellSize) + 0.0001");
		expect(source).toContain("vec2 pixel = gl_FragCoord.xy;");
		expect(source).toContain("float threshold = bayer4(floor(pixel * DITHER_SCALE)) + 0.0001;");
		expect(source).toContain("const float DITHER_SCALE = 0.5;");
	});

	it("draws cards, not the old lattice or the home ripples", () => {
		for (const removed of ["LATTICE_PITCH", "uCentersX", "uRadii", "smin(", "wobble("]) {
			expect(source).not.toContain(removed);
		}
		expect(source).not.toContain("uv.x + uv.y");
		expect(source).toContain("float roundedBox(vec2 point, vec2 halfSize, float corner)");
		expect(source).toContain("vec2 point = vec2(local.x / flipAbs, local.y);");
	});

	it("paints exactly one of the two palette colors per pixel", () => {
		expect(source).toContain("mix(uBase, uHint, step(threshold, share))");
		expect(source).not.toContain("mix(uHint, uBase");
		expect(source).not.toMatch(/\*=/);
	});

	it("keeps the void on the base color and adds hint to cards only", () => {
		expect(source).toContain("float light = 0.0;");
		expect(source).toContain("float share = clamp(light * (1.0 - uShade), 0.0, MAX_HINT_SHARE);");
		// INFO: the dim may only fade the card field, never the field colour.
		expect(source).not.toMatch(/mix\([^)]*uShade/);
	});

	it("maps the card back texture by luminance and alpha", () => {
		expect(source).toContain("texture(uCardBack, uv)");
		expect(source).toContain("float luma = dot(texel.rgb, LUMA);");
		expect(source).toContain("step(BACK_LUMA_CUT, luma)");
		expect(source).toContain("step(0.5, texel.a)");
	});

	it("falls back to a procedural back when the texture is missing", () => {
		expect(source).toContain("if (uHasCardBack > 0.5) return cardBackLight(point, halfSize);");
		expect(source).toContain("return proceduralBack(point, halfSize);");
		expect(source).toContain("float proceduralBack(vec2 point, vec2 halfSize) {");
	});

	it("shows the plain face field on the front and the back sprite behind", () => {
		expect(source).toContain("if (flip >= 0.0) return FACE_LIGHT;");
		expect(source).toContain("float face = cardFaceLight(point, halfSize, flip);");
	});

	it("flips by horizontal scale, not by a second texture", () => {
		expect(source).toContain("float flip = motion.w;");
		expect(source).toContain("float flipAbs = max(abs(flip), MIN_FLIP);");
		expect(source).toContain("step(0.0, flip)");
		expect(source).toContain("smoothstep(0.22, 0.42, abs(flip))");
		expect(source.match(/sampler2D/g)?.length).toBe(1);
	});

	it("smears along the card velocity at the 12 fps frame step", () => {
		expect(source).toContain(`const float FRAME_S = ${(1 / BACKDROP_MAX_FPS).toFixed(5)};`);
		expect(source).toContain("for (int lag = 1; lag <= SMEAR_SAMPLES; lag++)");
		expect(source).toContain("float age = float(lag) * FRAME_S;");
		expect(source).toContain("vec2 slide = local + velocityLocal * age;");
		expect(source).toContain("float turn = motion.z * age;");
	});

	it("keeps every pixel at most 10 of 16 hint so text stays readable", () => {
		const maxHint = Number(source.match(/const float MAX_HINT_SHARE = ([0-9.]+);/)?.[1]);
		expect(maxHint).toBe(0.625);
		expect(maxHint * 16).toBeLessThanOrEqual(10);
		expect(source).toContain("MAX_HINT_SHARE");
	});

	it("always writes alpha 1.0", () => {
		const writes = source.match(/fragColor\s*=[^;]*;/g) ?? [];
		expect(writes.length).toBeGreaterThan(0);
		for (const write of writes) {
			expect(write).toMatch(/^fragColor = vec4\(.*, 1\.0\);$/);
		}
		expect(source).not.toContain("discard");
	});

	it("keeps a deterministic still frame out of the card layout", () => {
		const still = backdropCardPoses(BACKDROP_STILL_TIME_S, 1440, 900);
		const again = backdropCardPoses(BACKDROP_STILL_TIME_S, 1440, 900);
		expect(Array.from(still.cards)).toEqual(Array.from(again.cards));
		expect(still.cards.some((value) => value !== 0)).toBe(true);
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
