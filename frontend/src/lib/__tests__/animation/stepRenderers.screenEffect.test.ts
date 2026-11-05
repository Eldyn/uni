import { describe, it, expect, vi, beforeEach, afterEach } from "vitest";
import { gsap } from "gsap";
import {
	createDefaultFlightPose,
	type RenderContext
} from "$components/game/animation/renderContext";
import { isEffectHandle, type EffectHandle } from "$components/game/animation/effectHandle";
import { screenEffectRenderer } from "$components/game/animation/stepRenderers/screenEffect";
import type { AnimationStep } from "$components/game/animation/types";
import { storeScreenEffect } from "$stores/screenEffect.svelte";
import { storeRenderSettings } from "$stores/renderSettings.svelte";
import { storeFxBudget } from "$stores/fxBudget.svelte";
import { storeAnimation } from "$stores/animation.svelte";
import { storeWebglCapability } from "$stores/webglCapability.svelte";
import { storePresentation } from "$stores/presentation.svelte";
import { SCREEN_EFFECT_DEFAULTS } from "$components/game/three/post/screenEffect";

const ctx: RenderContext = {
	getPose: () => createDefaultFlightPose(),
	resolveAnchor: () => [0, 0, 0]
};

function effectStep(payload: Record<string, unknown>): AnimationStep {
	return { op: "screenEffect", target: "screen", payload };
}

/** Mirrors how CardRegistry places a step: the handle's blocking timeline is
 *  added to the beat, and tests drive this beat clock by hand — GSAP's root
 *  ticker never runs under vitest. */
function beatFor(handle: EffectHandle, atS = 0): gsap.core.Timeline {
	const beat = gsap.timeline();
	beat.add(handle.blocking!, atS);
	return beat;
}

describe("screenEffect step renderer", () => {
	const originalReducedMotion = storeWebglCapability.reducedMotion;
	const originalAnimationEnabled = storeAnimation.enabled;
	const originalQuality = storePresentation.quality;
	const originalScreenEffects = storeRenderSettings.screenEffects;
	const originalScreenStackMax = storeFxBudget.screenStackMax;

	// jsdom has no WebGL, so the capability store reports the low tier and the
	// screen-effect gate is off. Open every gate for the paths that are
	// supposed to fire; the gate test closes the saved toggle again.
	beforeEach(() => {
		storeWebglCapability.reducedMotion = false;
		storeAnimation.enabled = true;
		storePresentation.quality = "high";
		storeRenderSettings.screenEffects = true;
		storeFxBudget.screenStackMax = 3;
		storeScreenEffect.clear();
	});

	afterEach(() => {
		storeScreenEffect.clear();
		storeWebglCapability.reducedMotion = originalReducedMotion;
		storeAnimation.enabled = originalAnimationEnabled;
		storePresentation.quality = originalQuality;
		storeRenderSettings.screenEffects = originalScreenEffects;
		storeFxBudget.screenStackMax = originalScreenStackMax;
		vi.restoreAllMocks();
	});

	it('fires the exact parsed effect under source "beat" and blocks for its duration', () => {
		const fire = vi.spyOn(storeScreenEffect, "fire");

		const result = screenEffectRenderer(
			effectStep({ effect: "vignette", intensity: 0.8, duration: 1.2 }),
			ctx
		);

		expect(fire).toHaveBeenCalledTimes(1);
		expect(fire).toHaveBeenCalledWith({ kind: "vignette", intensity: 0.8, duration: 1.2 }, "beat");
		expect(storeScreenEffect.activeCount).toBe(1);

		expect(isEffectHandle(result)).toBe(true);
		const handle = result as EffectHandle;
		expect(handle.persistent).toBe(false);
		expect(handle.blocking).not.toBeNull();
		expect(handle.blocking!.duration()).toBeCloseTo(1.2, 6);
	});

	it("fires the parser's defaults and clamps for a loose payload", () => {
		const fire = vi.spyOn(storeScreenEffect, "fire");

		screenEffectRenderer(effectStep({ effect: "grain" }), ctx);
		expect(fire).toHaveBeenCalledWith({ kind: "grain", ...SCREEN_EFFECT_DEFAULTS.grain }, "beat");

		screenEffectRenderer(effectStep({ effect: "blur", intensity: 5, duration: 99 }), ctx);
		expect(fire).toHaveBeenCalledWith({ kind: "blur", intensity: 1, duration: 10 }, "beat");
	});

	it("returns an already-complete no-op timeline while the gate is closed", () => {
		storeRenderSettings.screenEffects = false;
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		const result = screenEffectRenderer(
			effectStep({ effect: "vignette", intensity: 0.8, duration: 1.2 }),
			ctx
		);

		expect(isEffectHandle(result)).toBe(false);
		expect((result as gsap.core.Timeline).progress()).toBe(1);
		expect(storeScreenEffect.activeCount).toBe(0);
		expect(warn).not.toHaveBeenCalled();
	});

	it("warns once for an unknown kind and no-ops with a complete timeline", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});
		const fire = vi.spyOn(storeScreenEffect, "fire");

		const first = screenEffectRenderer(effectStep({ effect: "desaturate" }), ctx);
		const second = screenEffectRenderer(effectStep({ effect: "desaturate" }), ctx);

		expect(warn).toHaveBeenCalledTimes(1);
		expect(warn).toHaveBeenCalledWith(expect.stringContaining("desaturate"));
		expect(fire).not.toHaveBeenCalled();
		expect(storeScreenEffect.activeCount).toBe(0);
		for (const result of [first, second]) {
			expect(isEffectHandle(result)).toBe(false);
			expect((result as gsap.core.Timeline).progress()).toBe(1);
		}
	});

	it("skip() cancels the fired impulse exactly once", () => {
		const fire = vi.spyOn(storeScreenEffect, "fire");
		const cancel = vi.spyOn(storeScreenEffect, "cancel");

		const result = screenEffectRenderer(
			effectStep({ effect: "chromatic", intensity: 0.5, duration: 0.9 }),
			ctx
		);
		const handle = result as EffectHandle;
		const id = fire.mock.results[0]?.value;
		expect(id).not.toBeNull();
		expect(storeScreenEffect.activeCount).toBe(1);

		// Skipped mid-effect: the live impulse goes with the step.
		const beat = beatFor(handle);
		beat.progress(0.5);
		handle.skip();

		expect(cancel).toHaveBeenCalledTimes(1);
		expect(cancel).toHaveBeenCalledWith(id);
		expect(storeScreenEffect.activeCount).toBe(0);
		expect(beat.duration()).toBe(0);

		// A repeated skip must not cancel again.
		handle.skip();
		expect(cancel).toHaveBeenCalledTimes(1);
	});

	it("does not fire a fast-forwarded step", () => {
		const fire = vi.spyOn(storeScreenEffect, "fire");

		const result = screenEffectRenderer(effectStep({ effect: "vignette" }), {
			...ctx,
			fastForwarding: true
		});

		expect(fire).not.toHaveBeenCalled();
		expect(storeScreenEffect.activeCount).toBe(0);
		expect(isEffectHandle(result)).toBe(false);
		expect((result as gsap.core.Timeline).progress()).toBe(1);
	});

	it("lets a naturally completed effect expire without cancelling it", () => {
		const cancel = vi.spyOn(storeScreenEffect, "cancel");

		const result = screenEffectRenderer(
			effectStep({ effect: "vignette", intensity: 0.6, duration: 0.6 }),
			ctx
		);
		const handle = result as EffectHandle;

		// The beat plays to its end: the blocking timeline completes and the
		// controller's own tween expires the entry.
		beatFor(handle).progress(1);

		// A late skip must not reach the controller a second time.
		handle.skip();
		expect(cancel).not.toHaveBeenCalled();
	});
});
