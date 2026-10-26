import { describe, expect, it } from "vitest";
import {
	contributionSpritePlanes,
	type SpritePlane
} from "$components/game/three/contributionSprites";
import type { ComposedFace, ComposedFaceLayer } from "$components/game/three/faceCompositor";

function layer(slot: string, sprite?: string, tint?: string): ComposedFaceLayer {
	const entry: ComposedFaceLayer = {
		slot,
		band: "base",
		source: "uni:kind",
		parameters: {},
		surfaces: {}
	};
	if (sprite !== undefined) entry.sprite = sprite;
	if (tint !== undefined) entry.tint = tint;
	return entry;
}

function composed(layers: ComposedFaceLayer[]): ComposedFace {
	return {
		cacheKey: "face:test",
		kind: "uni:kind",
		defsGeneration: "1",
		tier: "high",
		face: {} as ComposedFace["face"],
		layers,
		members: [],
		diagnostics: []
	};
}

function zs(planes: SpritePlane[]): number[] {
	return planes.map((plane) => plane.z);
}

describe("contributionSpritePlanes", () => {
	it("returns no planes without a composed face", () => {
		expect(contributionSpritePlanes(undefined, 0.003, 0.005)).toEqual([]);
	});

	it("skips layers that carry a tint or shader only", () => {
		const planes = contributionSpritePlanes(
			composed([layer("base", undefined, "#ff0000"), layer("value", "v")]),
			0.003,
			0.005
		);

		expect(planes.map((plane) => plane.slot)).toEqual(["value"]);
	});

	it("keeps slot order and stacks the planes strictly between the band edges", () => {
		const planes = contributionSpritePlanes(
			composed([layer("base", "base"), layer("value", "value"), layer("overlay", "overlay")]),
			0.003,
			0.005
		);

		expect(planes.map((plane) => plane.slot)).toEqual(["base", "value", "overlay"]);
		const z = zs(planes);
		expect(z[0]).toBeGreaterThan(0.003);
		expect(z[0]).toBeLessThan(z[1]!);
		expect(z[1]).toBeLessThan(z[2]!);
		expect(z[2]).toBeLessThan(0.005);
	});

	it("carries the sprite URL and tint through unchanged", () => {
		const planes = contributionSpritePlanes(
			composed([layer("value", "/assets/mod/sfx/sound/low/abc", "#00ff00")]),
			0,
			1
		);

		expect(planes[0]).toMatchObject({
			slot: "value",
			sprite: "/assets/mod/sfx/sound/low/abc",
			tint: "#00ff00"
		});
	});
});
