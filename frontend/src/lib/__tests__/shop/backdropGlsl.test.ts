import { describe, it, expect } from "vitest";
import { BACKDROP_FRAGMENT_SOURCE } from "$lib/shop/backdrop.glsl";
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

	it("declares the palette, card, trail and texture uniforms", () => {
		for (const name of ["uBase", "uHint", "uShade", "uCardBack", "uHasCardBack", "uCardFaces"]) {
			expect(source).toMatch(new RegExp(`uniform (vec[234]|float|sampler2D) ${name};`));
		}
		expect(source).toMatch(/uniform int uFaceCount;/);
		expect(source).toMatch(/uniform int uFaceMask;/);
		for (const name of ["uCards", "uCardMotion", "uCardSize"]) {
			expect(source).toMatch(new RegExp(`${name}\\[CARD_COUNT\\];`));
		}
		expect(source).toContain("uniform vec4 uCardSize[CARD_COUNT];");
		expect(source).toContain("uniform vec4 uTrail[SMEAR_SAMPLES * CARD_COUNT];");
		expect(source).toContain("uniform float uTrailLimit;");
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

	it("maps palette art by distance from the base colour, not luminance", () => {
		expect(source).toContain("float paletteHint(vec4 texel) {");
		expect(source).toContain(
			"return step(PALETTE_EPSILON, length(texel.rgb - uBase)) * step(0.5, texel.a);"
		);
		const epsilon = shaderConstant("PALETTE_EPSILON");
		expect(epsilon).toBe(0.2);
		// INFO: the owner's blue is hint, black and the base are base.
		expect(colorDistance(HINT, BASE)).toBeGreaterThan(epsilon);
		expect(colorDistance([0, 0, 0], BASE)).toBeLessThan(epsilon);
		// INFO: a white grayscale fallback still reads as hint.
		expect(colorDistance([1, 1, 1], BASE)).toBeGreaterThan(epsilon);
		for (const removed of ["FACE_SOLID_CUT", "BACK_SOLID_CUT", "LUMA"]) {
			expect(source).not.toContain(removed);
		}
	});

	it("draws solid two-tone cards with no stipple", () => {
		expect(source).toContain("float solidHint = 0.0;");
		expect(source).toContain("solidHint = hint * (1.0 - border);");
		expect(source).not.toContain("smoothstep(");
		expect(source.match(/mix\(/g)?.length).toBe(1);
		expect(source).toContain("mix(uBase, uHint, hint)");
	});

	it("uses the Bayer matrix only on the motion trail", () => {
		expect(source).toContain(bayerDither);
		expect(source).toContain("float threshold = bayer4(floor(pixel * DITHER_SCALE)) + 0.0001;");
		expect(source).toContain("float ditherHint = step(threshold, trail);");
		expect(source).toContain("float hint = solidCovered > 0.5 ? solidHint : ditherHint;");
		expect(source).toContain(
			"float trail = clamp(trailShare * (1.0 - uShade), 0.0, MAX_TRAIL_SHARE);"
		);
		expect((source.match(/bayer4\(/g) ?? []).length).toBe(2); // chunk plus trail call
	});

	it("samples a dynamically counted face atlas", () => {
		expect(source).not.toContain("faceAtlasLight");
		expect(source).toContain("float faceCount = float(max(uFaceCount, 1));");
		expect(source).toContain(
			"float atlasX = (float(face) + clamp(cardUv.x, 0.005, 0.995)) / faceCount;"
		);
		expect(source).toContain("texture(uCardFaces, vec2(atlasX, clamp(cardUv.y, 0.005, 0.995)))");
		expect(source).toContain("if (faceReady(face)) return cardFacesHint(point, halfSize, face);");
	});

	it("keeps a solid slab edge and never collapses at 90 degrees", () => {
		expect(source).toContain("float edgeHalfWidth = max(cardSize.w, 1.0);");
		expect(source).toContain("float projectedHalfWidth = flipAbs * halfSize.x;");
		expect(source).toContain("float solidHalfWidth = max(projectedHalfWidth, edgeHalfWidth);");
		expect(source).toContain("float solidScale = solidHalfWidth / halfSize.x;");
		expect(source).toContain("if (projectedHalfWidth <= edgeHalfWidth) {");
		expect(source).toContain(
			"solidHint = step(edgeDistance, 0.0) * (1.0 - step(-edgeRim, edgeDistance));"
		);
		const start = source.indexOf("if (projectedHalfWidth <= edgeHalfWidth) {");
		const end = source.indexOf("} else {", start);
		expect(start).toBeGreaterThan(-1);
		expect(end).toBeGreaterThan(start);
		const edgeBranch = source.slice(start, end);
		expect(edgeBranch).toContain("roundedBox(local, vec2(edgeHalfWidth, halfSize.y), edgeCorner)");
		expect(edgeBranch).not.toContain("cardHint");
		expect(edgeBranch).not.toContain("texture");
		expect(source).toContain("float trailScale = max(flipAbs, TRAIL_MIN_FLIP);");
	});

	it("falls back per face and for the back", () => {
		expect(source).toContain("bool faceReady(int face) {");
		expect(source).toContain("((uFaceMask >> face) & 1) == 1");
		expect(source).toContain("return 1.0;");
		expect(source).toContain("if (uHasCardBack > 0.5) return cardBackHint(point, halfSize);");
		expect(source).toContain("return proceduralBackHint(point, halfSize);");
	});

	it("reads the trailing poses from the same pose function", () => {
		expect(source).toContain("vec4 trailPose = uTrail[(lag - 1) * CARD_COUNT + index];");
		expect(source).toContain("if (length(pose.xy - trailPose.xy) > uTrailLimit) continue;");
		expect(source).toContain("float weight = 1.0 - float(lag) / float(SMEAR_SAMPLES + 1);");
	});

	it("keeps the trail share bounded and the cards undimmed", () => {
		expect(shaderConstant("MAX_TRAIL_SHARE")).toBe(0.8);
		expect(source).not.toMatch(/solidHint\s*\*/);
		expect(source).toContain(
			"float trail = clamp(trailShare * (1.0 - uShade), 0.0, MAX_TRAIL_SHARE);"
		);
	});

	it("flips by horizontal scale and keeps the edge-on guard", () => {
		expect(source).toContain("float flip = motion.w;");
		expect(source).toContain("float flipAbs = abs(flip);");
		expect(source).toContain("step(0.0, flip)");
		expect(source.match(/sampler2D/g)?.length).toBe(2);
	});

	it("always writes exactly one of the two palette colors at alpha 1", () => {
		const writes = source.match(/fragColor\s*=[^;]*;/g) ?? [];
		expect(writes.length).toBe(1);
		expect(writes[0]).toBe("fragColor = vec4(mix(uBase, uHint, hint), 1.0);");
		expect(source).not.toContain("discard");
		expect(source).not.toContain("mix(uHint, uBase");
	});

	it("keeps the still frame deterministic", () => {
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
