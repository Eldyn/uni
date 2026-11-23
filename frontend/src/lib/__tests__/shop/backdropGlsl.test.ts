import { describe, it, expect } from "vitest";
import { BACKDROP_FRAGMENT_SOURCE } from "$lib/shop/backdrop.glsl";
import {
	BACKDROP_CARD_COUNT,
	BACKDROP_TRAIL_SAMPLES,
	backdropCardPoses
} from "$lib/shop/backdropCards";
import { BACKDROP_FACE_COUNT } from "$lib/shop/cardFaceAtlas";
import { BACKDROP_STILL_TIME_S } from "$lib/shop/backdropTiming";
import homeFragment from "$lib/shaders/rippleQuad.frag.glsl?raw";
import bayerDither from "$lib/shaders/chunks/bayerDither.glsl?raw";

const source = BACKDROP_FRAGMENT_SOURCE;

function shaderConstant(name: string): number {
	return Number(source.match(new RegExp(`const float ${name} = ([0-9.]+);`))?.[1]);
}

describe("backdrop fragment source", () => {
	it("starts with the GLSL ES 3.00 version line", () => {
		expect(source.startsWith("#version 300 es\n")).toBe(true);
	});

	it("declares the palette, card, trail and texture uniforms", () => {
		for (const name of ["uBase", "uHint", "uShade", "uCardBack", "uHasCardBack", "uCardFaces"]) {
			expect(source).toMatch(new RegExp(`uniform (vec[234]|float|sampler2D) ${name};`));
		}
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

	it("draws the same number of cards, faces and trail samples as the layout", () => {
		expect(BACKDROP_CARD_COUNT).toBe(11);
		expect(BACKDROP_FACE_COUNT).toBe(10);
		expect(BACKDROP_TRAIL_SAMPLES).toBe(4);
		expect(source).toContain(`const int CARD_COUNT = ${BACKDROP_CARD_COUNT};`);
		expect(source).toContain(`const int FACE_COUNT = ${BACKDROP_FACE_COUNT};`);
		expect(source).toContain(`const int SMEAR_SAMPLES = ${BACKDROP_TRAIL_SAMPLES};`);
	});

	it("draws solid two-tone cards with a hard sprite threshold", () => {
		expect(source).toContain(
			"return step(0.5, texel.a) * step(FACE_SOLID_CUT, dot(texel.rgb, LUMA));"
		);
		expect(source).toContain(
			"return step(0.5, texel.a) * step(BACK_SOLID_CUT, dot(texel.rgb, LUMA));"
		);
		expect(source).toContain("float solidHint = 0.0;");
		expect(source).toContain("solidHint = hint * (1.0 - border);");
		// INFO: a solid card has no soft ramp or mid share anywhere.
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
		const calls = source.match(/bayer4\(/g) ?? [];
		expect(calls.length).toBe(2); // the chunk definition plus the trail call
	});

	it("samples the committed face atlas by the card face value", () => {
		expect(source).toContain("int face = int(cardSize.z + 0.5);");
		expect(source).toContain("texture(uCardFaces, vec2(atlasX, clamp(cardUv.y, 0.005, 0.995)))");
		expect(source).toContain("if (faceReady(face)) return cardFacesHint(point, halfSize, face);");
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
		// INFO: the trail is the only path that sees uShade.
		expect(source).not.toMatch(/solidHint\s*\*/);
		expect(source).toContain(
			"float trail = clamp(trailShare * (1.0 - uShade), 0.0, MAX_TRAIL_SHARE);"
		);
	});

	it("flips by horizontal scale and keeps the edge-on guard", () => {
		expect(source).toContain("float flip = motion.w;");
		expect(source).toContain("float flipAbs = max(abs(flip), MIN_FLIP);");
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
