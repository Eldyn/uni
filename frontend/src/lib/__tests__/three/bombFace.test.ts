import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { describe, expect, it } from "vitest";
import {
	resolveFace,
	type FacePlan,
	type ResolvedFace
} from "$components/game/three/faceResolution";
import {
	CARD_ART_PX,
	hasStandardFaceArt,
	standardArtUrls
} from "$components/game/three/cardFaceAtlas";
import { CARD_LAYER_FACES, CARD_VALUE_FACES } from "$lib/cards/skinFaces";

const REPO_ROOT = resolve(__dirname, "../../../../..");

/** The bomb kind face exactly as the `test` mod declares it. */
function bombKindFace(): ResolvedFace {
	const kind = JSON.parse(readFileSync(resolve(REPO_ROOT, "mods/test/kinds/bomb.json"), "utf8"));
	return kind.kind.face as ResolvedFace;
}

/** The layers a resolved plan draws, bottom to top, as the renderer stacks them. */
function layerOrder(plan: FacePlan): string[] {
	return ["background", ...plan.keep];
}

const STANDARD_LAYER_ORDER = ["background", "value", "border"] as const;

describe("bomb card face", () => {
	it("is a standard text face, not a replacement mod PNG", () => {
		const face = bombKindFace();
		expect(face.kind).toBe("text");
		expect(face.art_mode).toBeUndefined();
		expect(face.art).toBeUndefined();
	});

	it("resolves to the standard layer stack: background, value, border", () => {
		const face = bombKindFace();
		const plan = resolveFace(face, "high");
		expect(plan.procedural).toBe(true);
		expect(plan.art).toBeNull();
		expect(plan.fallback).toBe("procedural");
		expect(plan.art_mode).toBe("inset");
		expect(plan.label).toBe("bomb");
		expect(layerOrder(plan)).toEqual([...STANDARD_LAYER_ORDER]);

		const names = standardArtUrls().map((source) => source.name);
		for (const layer of CARD_LAYER_FACES) expect(names).toContain(layer);
		expect(names).toContain(plan.label);
		expect(hasStandardFaceArt(plan.label)).toBe(true);
	});

	it("draws the same layer stack as a numbered face", () => {
		const seven = resolveFace({ kind: "text", label: "7" }, "high");
		expect(layerOrder(resolveFace(bombKindFace(), "high"))).toEqual(layerOrder(seven));
	});

	it("fails a face that resolves without the border layer", () => {
		const borderless = resolveFace({ ...bombKindFace(), keep: ["value"] }, "high");
		expect(layerOrder(borderless)).not.toEqual([...STANDARD_LAYER_ORDER]);
		expect(layerOrder(borderless)).toEqual(["background", "value"]);
	});

	it("is the same 43x60 canvas as the numbered faces", () => {
		const png = readFileSync(resolve(REPO_ROOT, "frontend/public/assets/cards/bomb.png"));
		expect(png.subarray(1, 4).toString("ascii")).toBe("PNG");
		const width = png.readUInt32BE(16);
		const height = png.readUInt32BE(20);
		const colourType = png.readUInt8(25);
		expect({ width, height }).toEqual(CARD_ART_PX);
		expect(colourType).toBe(6);
	});

	it("is a skin value face next to the numbered ones", () => {
		expect(CARD_VALUE_FACES).toContain("bomb");
	});
});
