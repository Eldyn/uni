import { describe, expect, it } from "vitest";
import { AnimationClip } from "three";
import { fitScale, selectClip } from "$components/game/three/modelPlayback";

describe("selectClip", () => {
	const tumble = new AnimationClip("tumble", 1, []);
	const land = new AnimationClip("land_6", 1, []);

	it("selects an exact named clip", () => {
		expect(selectClip([tumble, land], "land_6")).toBe(land);
	});

	it("returns null for an unknown or absent name", () => {
		expect(selectClip([tumble], "land_6")).toBeNull();
		expect(selectClip([tumble], undefined)).toBeNull();
		expect(selectClip([], "tumble")).toBeNull();
	});
});

describe("fitScale", () => {
	it("fits the largest dimension to the target", () => {
		expect(fitScale({ x: 2, y: 4, z: 1 }, 2)).toBe(0.5);
	});

	it("degrades to 1 for a degenerate box or target", () => {
		expect(fitScale({ x: 0, y: 0, z: 0 }, 1)).toBe(1);
		expect(fitScale({ x: 1, y: 1, z: 1 }, 0)).toBe(1);
		expect(fitScale({ x: Number.NaN, y: 1, z: 1 }, 1)).toBe(1);
	});
});
