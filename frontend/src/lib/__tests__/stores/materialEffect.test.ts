import { describe, it, expect, beforeEach, afterEach } from "vitest";
import { gsap } from "gsap";
import { parseMaterialEffectPayload, storeMaterialEffect } from "$stores/materialEffect.svelte";

/** Drives GSAP's root clock by hand so the tweens are deterministic. */
function advance(seconds: number): void {
	gsap.updateRoot(gsap.globalTimeline.time() + seconds);
}

describe("parseMaterialEffectPayload", () => {
	it("rejects a payload without rows", () => {
		expect(parseMaterialEffectPayload(undefined)).toBeNull();
		expect(parseMaterialEffectPayload({})).toBeNull();
		expect(parseMaterialEffectPayload({ params: [] })).toBeNull();
		expect(parseMaterialEffectPayload({ params: "x" })).toBeNull();
	});

	it("defaults duration, ease and revert", () => {
		expect(parseMaterialEffectPayload({ params: [[1, 2]] })).toEqual({
			params: [[1, 2]],
			duration: 0.3,
			ease: "power1.out",
			revert: true
		});
	});

	it("clamps duration to [0, 10]", () => {
		expect(parseMaterialEffectPayload({ params: [[1]], duration: 99 })?.duration).toBe(10);
		expect(parseMaterialEffectPayload({ params: [[1]], duration: -1 })?.duration).toBe(0);
		expect(parseMaterialEffectPayload({ params: [[1]], duration: Number.NaN })?.duration).toBe(0.3);
	});

	it("keeps an explicit ease and revert", () => {
		const parsed = parseMaterialEffectPayload({
			params: [[1]],
			ease: "none",
			revert: false
		});
		expect(parsed?.ease).toBe("none");
		expect(parsed?.revert).toBe(false);
	});

	it("clamps rows and columns through the shader parser", () => {
		const params = Array.from({ length: 10 }, () => [1, 2, 3, 4, 5]);
		const parsed = parseMaterialEffectPayload({ params });
		expect(parsed?.params).toHaveLength(8);
		expect(parsed?.params[0]).toHaveLength(4);
	});
});

describe("storeMaterialEffect", () => {
	beforeEach(() => {
		gsap.ticker.lagSmoothing(false);
		storeMaterialEffect.clear();
	});

	afterEach(() => {
		storeMaterialEffect.clear();
	});

	it("registers a card and reports it", () => {
		storeMaterialEffect.register("card-1", [[0, 0]]);
		expect(storeMaterialEffect.has("card-1")).toBe(true);
		expect(storeMaterialEffect.paramsFor("card-1")).toEqual([[0, 0]]);
		expect(storeMaterialEffect.has("card-2")).toBe(false);
		expect(storeMaterialEffect.paramsFor("card-2")).toBeUndefined();
	});

	it("tweens from the current rows to the target and bumps the revision", () => {
		storeMaterialEffect.register("card-1", [[0, 0]]);
		const before = storeMaterialEffect.revisionFor("card-1");
		const timeline = storeMaterialEffect.animate("card-1", {
			params: [[1, 0.5]],
			duration: 1,
			ease: "none",
			revert: false
		});
		expect(timeline.duration()).toBe(1);

		advance(0.5);
		const rows = storeMaterialEffect.paramsFor("card-1");
		expect(rows?.[0][0]).toBeCloseTo(0.5);
		expect(rows?.[0][1]).toBeCloseTo(0.25);
		expect(storeMaterialEffect.revisionFor("card-1")).toBeGreaterThan(before);
	});

	it("clears the override when a reverting tween completes", () => {
		storeMaterialEffect.register("card-1", [[0.25]]);
		storeMaterialEffect.animate("card-1", {
			params: [[1]],
			duration: 0.5,
			ease: "none",
			revert: true
		});
		advance(0.2);
		expect(storeMaterialEffect.paramsFor("card-1")?.[0][0]).toBeGreaterThan(0.25);
		advance(0.5);
		expect(storeMaterialEffect.paramsFor("card-1")).toEqual([[0.25]]);
	});

	it("keeps the target when revert is false", () => {
		storeMaterialEffect.register("card-1", [[0]]);
		storeMaterialEffect.animate("card-1", {
			params: [[2]],
			duration: 0.5,
			ease: "none",
			revert: false
		});
		advance(1);
		expect(storeMaterialEffect.paramsFor("card-1")).toEqual([[2]]);
	});

	it("returns copies, never the live rows", () => {
		storeMaterialEffect.register("card-1", [[0]]);
		const rows = storeMaterialEffect.paramsFor("card-1");
		rows![0][0] = 99;
		expect(storeMaterialEffect.paramsFor("card-1")).toEqual([[0]]);
	});

	it("fail-closes an animate on an unregistered card", () => {
		const timeline = storeMaterialEffect.animate("ghost", {
			params: [[1]],
			duration: 1,
			ease: "none",
			revert: false
		});
		expect(timeline.duration()).toBe(0);
		expect(storeMaterialEffect.has("ghost")).toBe(false);
	});

	it("drops a card on unregister and on clear", () => {
		storeMaterialEffect.register("card-1", [[0]]);
		storeMaterialEffect.register("card-2", [[0]]);
		expect(storeMaterialEffect.activeCount).toBe(2);
		storeMaterialEffect.unregister("card-1");
		expect(storeMaterialEffect.has("card-1")).toBe(false);
		storeMaterialEffect.clear();
		expect(storeMaterialEffect.activeCount).toBe(0);
	});
});
