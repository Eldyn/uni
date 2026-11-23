import { describe, it, expect } from "vitest";
import { BACKDROP_FRAGMENT_SOURCE, BACKDROP_TRAIL_DITHER } from "$lib/shop/backdrop.glsl";
import {
	BACKDROP_CARD_COUNT,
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
const HINT = [44 / 255, 53 / 255, 77 / 255];

describe("backdrop fragment source", () => {
	it("starts with the GLSL ES 3.00 version line", () => {
		expect(source.startsWith("#version 300 es\n")).toBe(true);
	});

	it("declares the palette, card, trail, field and hole uniforms", () => {
		for (const name of [
			"uBase",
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
		for (const name of ["uFieldLineShare", "uHoleGlowRadius", "uHoleGlowShare", "uTrailLimit"]) {
			expect(source).toMatch(new RegExp(`uniform float ${name};`));
		}
		expect(source).toContain("uniform vec4 uOrbits[FIELD_LINE_COUNT];");
		expect(source).toContain("uniform vec4 uTrail[SMEAR_SAMPLES * CARD_COUNT];");
		expect(source).toContain("uniform vec4 uCardSize[CARD_COUNT];");
		for (const removed of ["uDim", "uPixelSize", "uAccent", "uResolution", "uTime"]) {
			expect(source).not.toContain(removed);
		}
	});

	it("draws the same number of cards and trail samples as the layout", () => {
		expect(BACKDROP_CARD_COUNT).toBe(11);
		expect(BACKDROP_TRAIL_SAMPLES).toBe(4);
		expect(source).toContain(`const int CARD_COUNT = ${BACKDROP_CARD_COUNT};`);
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
		for (const removed of ["FACE_SOLID_CUT", "BACK_SOLID_CUT", "LUMA", "texelColour"]) {
			expect(source).not.toContain(removed);
		}
	});

	it("crops the face to the painted body inside the atlas cell", () => {
		expect(source).toContain("vec2 cellUv = uFaceUvRect.xy + cardUv * uFaceUvRect.zw;");
		expect(source).toContain(
			"float atlasX = (float(face) + clamp(cellUv.x, 0.005, 0.995)) / faceCount;"
		);
		expect(source).toContain("vec2 cardUv = clamp(");
	});

	it("draws solid cards and gives the silhouette to the sprite alpha", () => {
		expect(source).toContain("float opaque = step(0.5, texel.a);");
		expect(source).toContain("solidHint = ink.y;");
		expect(source).toContain("solidCovered = ink.x;");
		expect(source).not.toContain("smoothstep(");
		expect(source.match(/mix\(/g)?.length).toBe(1);
		expect(source).toContain("mix(uBase, uHint, hint)");
	});

	it("keeps the trail outside every card rectangle", () => {
		expect(source).toContain("if (boxDistance > 0.0) {");
		expect(source).toContain("rectCovered = 1.0;");
		expect(source).toContain("(1.0 - rectCovered)");
	});

	it("defaults the trail to a solid ghost and keeps the dithered path", () => {
		expect(BACKDROP_TRAIL_DITHER).toBe(false);
		expect(source).toContain("const bool TRAIL_DITHER = false;");
		expect(source).toContain(
			"float trailHint = TRAIL_DITHER ? step(threshold, trail) : step(0.5, trailCoverage);"
		);
		expect(source).toContain("const float TRAIL_RIM_SHARE = 0.07;");
		expect(source).toContain("float rim = min(halfSize.x, halfSize.y) * TRAIL_RIM_SHARE;");
		expect(source).toContain(
			"float trail = clamp(trailCoverage * (1.0 - uShade), 0.0, MAX_TRAIL_SHARE);"
		);
	});

	it("draws thin dithered orbit field lines", () => {
		expect(source).toContain("uniform vec4 uOrbits[FIELD_LINE_COUNT];");
		expect(source).toContain("for (int index = 0; index < FIELD_LINE_COUNT; index++) {");
		expect(source).toContain("float fieldLineShare(vec2 pixel) {");
		expect(source).toContain("vec2 q = (pixel - orbit.xy) / radii;");
		expect(source).toContain("float gap = abs(level) / max(length(gradient), 0.0001);");
		expect(source).toContain("(1.0 - step(FIELD_LINE_WIDTH, gap)) * uFieldLineShare");
		expect(shaderConstant("FIELD_LINE_WIDTH")).toBeLessThanOrEqual(1);
	});

	it("draws the focal card with a stepped ring halo", () => {
		expect(source).toContain("vec2 holeLocal = vec2(");
		expect(source).toContain("if (abs(holeLocal.x) <= uHoleHalfSize.x");
		expect(source).toContain("float holeHaloShare(vec2 pixel) {");
		expect(source).toContain("float ring = 1.0 - step(HALO_WIDTH, abs(radius - uHoleGlowRadius));");
		expect(source).toContain("HALO_OUTER_SCALE");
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
		expect(source).toContain("if (uHasCardBack > 0.5) return backInk(point, halfSize);");
		expect(source).toContain("if (uHasHole > 0.5) {");
		expect(source).toContain("if (uHasCardBack > 0.5) return backInk(point, halfSize);");
		expect(source).toContain("return vec2(1.0, proceduralHoleHint(point, halfSize));");
	});

	it("reads trailing poses from the same pose function", () => {
		expect(source).toContain("vec4 trailPose = uTrail[(lag - 1) * CARD_COUNT + index];");
		expect(source).toContain("if (length(pose.xy - trailPose.xy) > uTrailLimit) continue;");
	});

	it("always writes exactly one of the two palette colors at alpha 1", () => {
		const writes = source.match(/fragColor\s*=[^;]*;/g) ?? [];
		expect(writes.length).toBe(1);
		expect(writes[0]).toBe("fragColor = vec4(mix(uBase, uHint, hint), 1.0);");
		expect(source).not.toContain("discard");
		expect(source).not.toContain("mix(uHint, uBase");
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
