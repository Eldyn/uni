import { describe, it, expect } from "vitest";
import { BACKDROP_FRAGMENT_SOURCE, BACKDROP_TRAIL_DITHER } from "$lib/shop/backdrop.glsl";
import {
	BACKDROP_CARD_COUNT,
	BACKDROP_POLE_COUNT,
	BACKDROP_TRAIL_ENABLED,
	BACKDROP_TRAIL_SAMPLES,
	backdropCardPoses
} from "$lib/shop/backdropCards";
import { BACKDROP_STILL_TIME_S } from "$lib/shop/backdropTiming";
import homeFragment from "$lib/shaders/rippleQuad.frag.glsl?raw";
import bayerDither from "$lib/shaders/chunks/bayerDither.glsl?raw";

const source = BACKDROP_FRAGMENT_SOURCE;

function shaderConstant(name: string): number {
	return Number(source.match(new RegExp(`const float ${name} = ([0-9.]+);`))?.[1]);
}

function colorDistance(first: number[], second: number[]): number {
	return Math.hypot(first[0] - second[0], first[1] - second[1], first[2] - second[2]);
}

const BASE = [22 / 255, 23 / 255, 29 / 255];
const MID = [28 / 255, 35 / 255, 53 / 255];
const HINT = [44 / 255, 53 / 255, 77 / 255];

describe("backdrop fragment source", () => {
	it("starts with the GLSL ES 3.00 version line", () => {
		expect(source.startsWith("#version 300 es\n")).toBe(true);
	});

	it("declares the palette, card, field and hole uniforms", () => {
		for (const name of [
			"uBase",
			"uMid",
			"uHint",
			"uShade",
			"uCardBack",
			"uHasCardBack",
			"uCardFaces",
			"uHole",
			"uHasHole"
		]) {
			expect(source).toMatch(new RegExp(`uniform (vec[234]|float|sampler2D) ${name};`));
		}
		for (const name of ["uFaceCount", "uFaceMask"]) {
			expect(source).toMatch(new RegExp(`uniform int ${name};`));
		}
		for (const name of ["uFaceUvRect", "uHoleCenter", "uHoleHalfSize", "uHoleRotation"]) {
			expect(source).toMatch(new RegExp(`uniform vec[24] ${name};`));
		}
		for (const name of ["uFieldLineShare", "uFieldPhase", "uHoleGlowRadius", "uHoleGlowStrength"]) {
			expect(source).toMatch(new RegExp(`uniform float ${name};`));
		}
		expect(source).toContain("uniform vec4 uOrbits[FIELD_LINE_COUNT];");
		expect(source).toContain("uniform vec4 uCardSize[CARD_COUNT];");
		for (const removed of ["uDim", "uPixelSize", "uAccent", "uResolution", "uTime"]) {
			expect(source).not.toContain(removed);
		}
	});

	it("draws the same number of cards, field lines and trail samples as the layout", () => {
		expect(BACKDROP_CARD_COUNT).toBe(11);
		expect(BACKDROP_POLE_COUNT).toBe(4);
		expect(BACKDROP_TRAIL_SAMPLES).toBe(4);
		expect(source).toContain(`const int CARD_COUNT = ${BACKDROP_CARD_COUNT};`);
		expect(source).toContain(`const int FIELD_LINE_COUNT = ${BACKDROP_POLE_COUNT};`);
		expect(source).toContain(`const int SMEAR_SAMPLES = ${BACKDROP_TRAIL_SAMPLES};`);
	});

	it("maps the palette by colour distance, not luminance", () => {
		expect(source).toContain("vec2 texelInk(vec4 texel) {");
		expect(source).toContain("step(PALETTE_EPSILON, length(texel.rgb - uBase))");
		expect(source).toContain("step(0.5, texel.a)");
		const epsilon = shaderConstant("PALETTE_EPSILON");
		expect(epsilon).toBe(0.2);
		expect(colorDistance(HINT, BASE)).toBeGreaterThan(epsilon);
		expect(colorDistance([0, 0, 0], BASE)).toBeLessThan(epsilon);
		// INFO: mid is the broad glow tone, between base and hint.
		expect(colorDistance(MID, BASE)).toBeLessThan(colorDistance(HINT, BASE));
		for (const removed of ["FACE_SOLID_CUT", "BACK_SOLID_CUT", "LUMA", "texelColour"]) {
			expect(source).not.toContain(removed);
		}
	});

	it("samples the whole face cell so the frame and pips are present", () => {
		expect(source).toContain("vec2 cellUv = uFaceUvRect.xy + cardUv * uFaceUvRect.zw;");
		expect(source).toContain("vec2 cardUv = clamp(");
		expect(source).toContain("return texelInk(texture(uCardFaces, vec2(atlasX");
	});

	it("draws solid palette cards and leaves the glow and lines dither", () => {
		expect(source).toContain("float opaque = step(0.5, texel.a);");
		expect(source).toContain("solidHint = ink.y;");
		expect(source).toContain("solidCovered = ink.x;");
		// INFO: the card path has no mid share; the glow uses mid.
		expect(source).toContain("if (midLit > 0.5) colour = uMid;");
		expect(source).toContain("if (hintLit > 0.5) colour = uHint;");
		expect(source).toContain("if (solidCovered > 0.5) colour = mix(uBase, uHint, solidHint);");
	});

	it("disables the motion smear and keeps its code behind the switch", () => {
		expect(BACKDROP_TRAIL_ENABLED).toBe(false);
		expect(BACKDROP_TRAIL_DITHER).toBe(false);
		expect(source).toContain("#define TRAIL_ENABLED 0");
		expect(source).toContain("#if TRAIL_ENABLED");
		expect(source).toContain("uniform vec4 uTrail[SMEAR_SAMPLES * CARD_COUNT];");
		expect(source).toContain(
			"float trailHint = TRAIL_DITHER ? step(threshold, trail) : step(0.5, trailCoverage);"
		);
	});

	it("draws wavy dithered field lines a few pixels wide", () => {
		expect(source).toContain("float fieldLineShare(vec2 pixel) {");
		expect(source).toContain("for (int index = 0; index < FIELD_LINE_COUNT; index++) {");
		expect(source).toContain("float angle = atan(q.y, q.x);");
		expect(source).toContain(
			"float wave = FIELD_WAVE_AMPLITUDE * sin(angle * FIELD_WAVE_LOBES + uFieldPhase + float(index));"
		);
		expect(source).toContain("float gap = abs(level) / max(length(gradient), 0.0001);");
		expect(source).toContain("(1.0 - step(FIELD_LINE_WIDTH, gap)) * uFieldLineShare");
		const width = shaderConstant("FIELD_LINE_WIDTH");
		expect(width).toBeGreaterThanOrEqual(2.5);
		expect(width).toBeLessThanOrEqual(3);
	});

	it("draws a broad diffuse dithered glow, not rings", () => {
		expect(source).toContain("float holeGlowT(vec2 pixel) {");
		expect(source).toContain(
			"return clamp(1.0 - (distanceToHole - core) / (radius - core), 0.0, 1.0);"
		);
		expect(source).toContain("float midShare = glowT * GLOW_MID_SHARE * strength;");
		expect(source).toContain(
			"float hintShare = smoothstep(0.55, 1.0, glowT) * GLOW_HINT_SHARE * strength;"
		);
		expect(shaderConstant("GLOW_MID_SHARE")).toBe(0.85);
		expect(shaderConstant("GLOW_HINT_SHARE")).toBe(0.45);
		for (const removed of ["HALO_WIDTH", "HALO_OUTER_SCALE", "HALO_OUTER_SHARE"]) {
			expect(source).not.toContain(removed);
		}
		expect(source).toContain("vec2 ink = holeInk(holeLocal, uHoleHalfSize);");
	});

	it("keeps a solid slab edge and never collapses at 90 degrees", () => {
		expect(source).toContain("float edgeHalfWidth = max(cardSize.w, 1.0);");
		expect(source).toContain("float projectedHalfWidth = flipAbs * halfSize.x;");
		expect(source).toContain("float solidHalfWidth = max(projectedHalfWidth, edgeHalfWidth);");
		expect(source).toContain("if (projectedHalfWidth <= edgeHalfWidth) {");
		const start = source.indexOf("if (projectedHalfWidth <= edgeHalfWidth) {");
		const end = source.indexOf("} else {", start);
		expect(start).toBeGreaterThan(-1);
		expect(end).toBeGreaterThan(start);
		const edgeBranch = source.slice(start, end);
		expect(edgeBranch).toContain("roundedBox(local, vec2(edgeHalfWidth, halfSize.y), edgeCorner)");
		expect(edgeBranch).not.toContain("cardInk");
		expect(edgeBranch).not.toContain("texture");
	});

	it("falls back per face and for the back", () => {
		expect(source).toContain("bool faceReady(int face) {");
		expect(source).toContain("((uFaceMask >> face) & 1) == 1");
		expect(source).toContain("return vec2(silhouetteCoverage(point, halfSize), 1.0);");
		expect(source).toContain(
			"return vec2(silhouetteCoverage(point, halfSize), proceduralBackHint(point, halfSize));"
		);
		expect(source).toContain("if (uHasHole > 0.5) {");
	});

	it("masks the back by the front silhouette, not its own rectangle", () => {
		expect(source).toContain("float faceAlpha(vec2 point, vec2 halfSize, int face) {");
		expect(source).toContain(
			"? faceAlpha(point, halfSize, face)\n\t\t: silhouetteCoverage(point, halfSize);"
		);
		expect(source).toContain("return vec2(coverage, coverage * hint);");
	});

	it("suppresses the glow and lines only on opaque card pixels", () => {
		expect(source).toContain("opaqueCovered = max(opaqueCovered, solidCovered);");
		expect(source).toContain("fieldLineShare(pixel) * (1.0 - opaqueCovered) * (1.0 - uShade)");
		expect(source).toContain("holeGlowT(pixel) * (1.0 - opaqueCovered)");
		expect(source).not.toContain("rectCovered");
	});

	it("always writes exactly one palette color at alpha 1", () => {
		const writes = source.match(/fragColor\s*=[^;]*;/g) ?? [];
		expect(writes.length).toBe(1);
		expect(writes[0]).toBe("fragColor = vec4(colour, 1.0);");
		expect(source).not.toContain("discard");
	});

	it("keeps the still frame deterministic", () => {
		const still = backdropCardPoses(BACKDROP_STILL_TIME_S, 864, 540);
		const again = backdropCardPoses(BACKDROP_STILL_TIME_S, 864, 540);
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
