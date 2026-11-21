import { describe, it, expect, beforeEach, afterEach, vi } from "vitest";
import { gsap } from "gsap";
import { materialEffectRenderer } from "$components/game/animation/stepRenderers/materialEffect";
import { storeMaterialEffect } from "$stores/materialEffect.svelte";
import type { RenderContext } from "$components/game/animation/renderContext";

function advance(seconds: number): void {
	gsap.updateRoot(gsap.globalTimeline.time() + seconds);
}

const ctx: RenderContext = {
	getPose: () => ({
		x: 0,
		y: 0,
		z: 0,
		spinDeg: 0,
		flipDeg: 0,
		scale: 1,
		turned: false,
		opacity: 1
	}),
	resolveAnchor: () => [0, 0, 0]
};

describe("materialEffectRenderer", () => {
	beforeEach(() => {
		gsap.ticker.lagSmoothing(false);
		storeMaterialEffect.clear();
	});

	afterEach(() => {
		storeMaterialEffect.clear();
		vi.restoreAllMocks();
	});

	it("warns once and completes when the step has no params", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});
		const step = { op: "materialEffect", target: "card:1", payload: {} };
		const first = materialEffectRenderer(step, ctx);
		const second = materialEffectRenderer(step, ctx);
		expect(first.progress()).toBe(1);
		expect(second.progress()).toBe(1);
		expect(warn).toHaveBeenCalledTimes(1);
		expect(warn.mock.calls[0][0]).toContain("no params");
	});

	it("warns and completes for a card without a live shader", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});
		const timeline = materialEffectRenderer(
			{ op: "materialEffect", target: "card:2", payload: { params: [[1]] } },
			ctx
		);
		expect(timeline.progress()).toBe(1);
		expect(warn.mock.calls[0][0]).toContain("no live shader");
	});

	it("returns a timeline as long as the payload duration", () => {
		storeMaterialEffect.register("3", [[0]]);
		const timeline = materialEffectRenderer(
			{
				op: "materialEffect",
				target: "card:3",
				payload: { params: [[1]], duration: 0.4, ease: "none", revert: false }
			},
			ctx
		);
		expect(timeline.duration()).toBeCloseTo(0.4);
	});

	it("drives the store rows toward the payload target", () => {
		storeMaterialEffect.register("4", [[0]]);
		materialEffectRenderer(
			{
				op: "materialEffect",
				target: "card:4",
				payload: { params: [[1]], duration: 0.4, ease: "none", revert: false }
			},
			ctx
		);
		advance(0.2);
		expect(storeMaterialEffect.paramsFor("4")?.[0][0]).toBeCloseTo(0.5);
	});

	it("plays nothing while fast-forwarding", () => {
		storeMaterialEffect.register("5", [[0]]);
		const before = storeMaterialEffect.revisionFor("5");
		const timeline = materialEffectRenderer(
			{
				op: "materialEffect",
				target: "card:5",
				payload: { params: [[1]], duration: 0.4, ease: "none" }
			},
			{ ...ctx, fastForwarding: true }
		);
		expect(timeline.progress()).toBe(1);
		expect(storeMaterialEffect.revisionFor("5")).toBe(before);
	});
});
