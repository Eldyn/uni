import { describe, it, expect, beforeEach, afterEach, vi } from "vitest";
import { gsap } from "gsap";
import { storeScreenEffect } from "$stores/screenEffect.svelte";
import { storeRenderSettings } from "$stores/renderSettings.svelte";
import { storeFxBudget } from "$stores/fxBudget.svelte";
import { storeAnimation } from "$stores/animation.svelte";
import { storeWebglCapability } from "$stores/webglCapability.svelte";
import { storePresentation } from "$stores/presentation.svelte";
import {
	SCREEN_EFFECT_KINDS,
	intensityAt,
	type ScreenEffect,
	type ScreenEffectKind
} from "$components/game/three/post/screenEffect";

const originalReducedMotion = storeWebglCapability.reducedMotion;
const originalAnimationEnabled = storeAnimation.enabled;
const originalQuality = storePresentation.quality;
const originalScreenEffects = storeRenderSettings.screenEffects;
const originalScreenStackMax = storeFxBudget.screenStackMax;

/** Drives GSAP's root clock by hand so the effect envelopes are deterministic. */
function advance(seconds: number): void {
	gsap.updateRoot(gsap.globalTimeline.time() + seconds);
}

function fireEffect(effect: ScreenEffect, source = "beat"): string | null {
	return storeScreenEffect.fire(effect, source);
}

/** The zero record every test starts and ends on, keyed by every kind. */
function zeroValues(): Record<ScreenEffectKind, number> {
	const values = {} as Record<ScreenEffectKind, number>;
	for (const kind of SCREEN_EFFECT_KINDS) values[kind] = 0;
	return values;
}

function expectValuesZero(): void {
	expect(storeScreenEffect.values).toEqual(zeroValues());
}

describe("storeScreenEffect", () => {
	beforeEach(() => {
		gsap.ticker.lagSmoothing(false);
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

	it("starts idle: nothing live and a fresh zero record for every kind", () => {
		expect(storeScreenEffect.activeCount).toBe(0);
		expect(storeScreenEffect.values).toEqual(zeroValues());
		expect(Object.keys(storeScreenEffect.values).sort()).toEqual([...SCREEN_EFFECT_KINDS].sort());
		// A fresh object on every read, never a cached or partial record.
		expect(storeScreenEffect.values).not.toBe(storeScreenEffect.values);
	});

	it("hands out distinct ids from a monotonic counter", () => {
		const first = fireEffect({ kind: "vignette", intensity: 0.6, duration: 10 });
		const second = fireEffect({ kind: "grain", intensity: 0.25, duration: 10 });
		expect(first).toMatch(/^\d+$/);
		expect(second).toMatch(/^\d+$/);
		expect(second).not.toBe(first);
		// Consecutive fires consume consecutive counter values.
		expect(Number(second) - Number(first)).toBe(1);
		expect(storeScreenEffect.activeCount).toBe(2);
	});

	it("rides the envelope through attack, peak, tail and back to zero", () => {
		const effect: ScreenEffect = { kind: "chromatic", intensity: 0.35, duration: 0.6 };
		storeScreenEffect.fire(effect);
		expect(storeScreenEffect.activeCount).toBe(1);
		// A fresh fire sits at the envelope's start: elapsed 0 reads zero.
		expectValuesZero();

		advance(0.075);
		expect(storeScreenEffect.values.chromatic).toBeGreaterThan(0);
		expect(storeScreenEffect.values.chromatic).toBeCloseTo(intensityAt(0.075, 0.6, 0.35), 5);

		// Elapsed 0.3: the hold window, i.e. the peak.
		advance(0.225);
		expect(storeScreenEffect.values.chromatic).toBeCloseTo(intensityAt(0.3, 0.6, 0.35), 5);

		// Elapsed 0.5: the release window, i.e. the tail.
		advance(0.2);
		expect(storeScreenEffect.values.chromatic).toBeGreaterThan(0);
		expect(storeScreenEffect.values.chromatic).toBeCloseTo(intensityAt(0.5, 0.6, 0.35), 5);

		advance(0.11);
		expectValuesZero();
		expect(storeScreenEffect.activeCount).toBe(0);
	});

	it("composes the maximum when one kind has several live entries", () => {
		fireEffect({ kind: "vignette", intensity: 0.3, duration: 10 });
		fireEffect({ kind: "vignette", intensity: 0.9, duration: 10 });
		advance(1);
		// Both sit in the hold window: the stronger entry wins the kind and
		// the other kinds stay at zero.
		expect(storeScreenEffect.values.vignette).toBeCloseTo(0.9, 5);
		expect(storeScreenEffect.values.chromatic).toBe(0);
	});

	it("drops the oldest live entry at the cap", () => {
		storeFxBudget.screenStackMax = 2;
		const first = fireEffect({ kind: "vignette", intensity: 0.9, duration: 10 });
		const second = fireEffect({ kind: "grain", intensity: 0.25, duration: 10 });
		advance(3);

		const third = fireEffect({ kind: "blur", intensity: 0.5, duration: 10 });
		expect(storeScreenEffect.activeCount).toBe(2);
		// The oldest gave way: cancelling the dropped id changes nothing.
		storeScreenEffect.cancel(first!);
		expect(storeScreenEffect.activeCount).toBe(2);
		// The composition holds only the survivors' values (the newcomer is
		// at progress 0, i.e. at the envelope's start).
		expect(storeScreenEffect.values.vignette).toBe(0);
		expect(storeScreenEffect.values.grain).toBeCloseTo(intensityAt(3, 10, 0.25), 5);
		expect(storeScreenEffect.values.blur).toBe(0);
		storeScreenEffect.cancel(second!);
		expect(storeScreenEffect.activeCount).toBe(1);
		expect(third).not.toBeNull();
	});

	it("cancel stops one effect and no callback fires after removal", () => {
		const id = fireEffect({ kind: "vignette", intensity: 0.6, duration: 10 });
		advance(1);
		expect(storeScreenEffect.values.vignette).toBeGreaterThan(0);

		storeScreenEffect.cancel(id!);
		expect(storeScreenEffect.activeCount).toBe(0);
		expectValuesZero();

		// The killed tween never fires again: nothing comes back.
		advance(2);
		expect(storeScreenEffect.activeCount).toBe(0);
		expectValuesZero();
	});

	it("clear(source) stops only that writer's entries", () => {
		const beat = fireEffect({ kind: "vignette", intensity: 0.6, duration: 10 });
		const grain = fireEffect({ kind: "grain", intensity: 0.25, duration: 10 }, "presentation");
		const blur = fireEffect({ kind: "blur", intensity: 0.5, duration: 10 }, "presentation");
		advance(1);
		expect(storeScreenEffect.activeCount).toBe(3);

		storeScreenEffect.clear("beat");
		expect(storeScreenEffect.activeCount).toBe(2);
		expect(storeScreenEffect.values.vignette).toBe(0);
		expect(storeScreenEffect.values.grain).toBeGreaterThan(0);
		expect(storeScreenEffect.values.blur).toBeGreaterThan(0);

		storeScreenEffect.clear("presentation");
		expect(storeScreenEffect.activeCount).toBe(0);
		expectValuesZero();

		// Every killed tween is dead: nothing comes back.
		advance(3);
		expect(storeScreenEffect.activeCount).toBe(0);
		expectValuesZero();
		expect(beat).not.toBeNull();
		expect(grain).not.toBeNull();
		expect(blur).not.toBeNull();
	});

	it("treats a zero, negative or non-finite duration as a no-op", () => {
		const toSpy = vi.spyOn(gsap, "to");
		expect(fireEffect({ kind: "vignette", intensity: 0.6, duration: 0 })).toBeNull();
		expect(fireEffect({ kind: "vignette", intensity: 0.6, duration: -1 })).toBeNull();
		expect(fireEffect({ kind: "vignette", intensity: 0.6, duration: Number.NaN })).toBeNull();
		// Refused before any tween exists.
		expect(toSpy).not.toHaveBeenCalled();
		expect(storeScreenEffect.activeCount).toBe(0);
		expectValuesZero();
		advance(0.5);
		expectValuesZero();
	});

	it("refuses a bad record instead of throwing", () => {
		const bloom = { kind: "bloom", intensity: 0.5, duration: 0.6 } as unknown as ScreenEffect;
		expect(() => storeScreenEffect.fire(bloom)).not.toThrow();
		expect(storeScreenEffect.fire(bloom)).toBeNull();
		expect(storeScreenEffect.fire(null as unknown as ScreenEffect)).toBeNull();
		expect(storeScreenEffect.fire("grain" as unknown as ScreenEffect)).toBeNull();
		expect(
			storeScreenEffect.fire({ kind: "blur", intensity: Number.NaN, duration: 0.6 })
		).toBeNull();
		expect(storeScreenEffect.activeCount).toBe(0);
		expectValuesZero();
	});

	it("no-ops while any gate is engaged", () => {
		const gates: [string, () => void][] = [
			["the saved toggle is off", () => (storeRenderSettings.screenEffects = false)],
			["reduced motion is on", () => (storeWebglCapability.reducedMotion = true)],
			["animations are off", () => (storeAnimation.enabled = false)],
			["the quality tier is low", () => (storePresentation.quality = "low")]
		];
		for (const [name, engage] of gates) {
			storeScreenEffect.clear();
			engage();
			expect(fireEffect({ kind: "grain", intensity: 0.25, duration: 0.6 }), name).toBeNull();
			expect(storeScreenEffect.activeCount, name).toBe(0);
			expectValuesZero();
			advance(0.1);
			expectValuesZero();
		}
	});

	it("no-ops when the screen-effect budget is zero", () => {
		storeFxBudget.screenStackMax = 0;
		expect(fireEffect({ kind: "grain", intensity: 0.25, duration: 0.6 })).toBeNull();
		expect(storeScreenEffect.activeCount).toBe(0);
		expectValuesZero();
	});

	it("reads zeros while a gate engages mid-effect, and resumes when it lifts", () => {
		fireEffect({ kind: "vignette", intensity: 0.6, duration: 10 });
		advance(1);
		expect(storeScreenEffect.values.vignette).toBeGreaterThan(0);

		storeWebglCapability.reducedMotion = true;
		expectValuesZero();
		advance(1);
		// The entry keeps running behind the gate: the read is blanked, not
		// the stack.
		expectValuesZero();

		storeWebglCapability.reducedMotion = false;
		expect(storeScreenEffect.values.vignette).toBeGreaterThan(0);
		expect(storeScreenEffect.activeCount).toBe(1);
	});

	describe("sync", () => {
		it("fires the desired list and leaves live entries alone on an unchanged recompute", () => {
			const effects: ScreenEffect[] = [
				{ kind: "vignette", intensity: 0.6, duration: 10 },
				{ kind: "grain", intensity: 0.25, duration: 10 }
			];
			storeScreenEffect.sync("affliction", effects);
			expect(storeScreenEffect.activeCount).toBe(2);

			advance(3);
			expect(storeScreenEffect.values.vignette).toBeCloseTo(intensityAt(3, 10, 0.6), 5);

			// A recompute with an identical list: no restart, the envelopes keep
			// running from their elapsed progress.
			storeScreenEffect.sync("affliction", [...effects]);
			expect(storeScreenEffect.activeCount).toBe(2);
			expect(storeScreenEffect.values.vignette).toBeCloseTo(intensityAt(3, 10, 0.6), 5);

			advance(1);
			expect(storeScreenEffect.values.vignette).toBeCloseTo(intensityAt(4, 10, 0.6), 5);
			expect(storeScreenEffect.values.grain).toBeCloseTo(intensityAt(4, 10, 0.25), 5);
		});

		it("cancels the entries whose keys disappeared", () => {
			storeScreenEffect.sync("affliction", [
				{ kind: "vignette", intensity: 0.6, duration: 10 },
				{ kind: "grain", intensity: 0.25, duration: 10 }
			]);
			advance(1);

			storeScreenEffect.sync("affliction", [{ kind: "vignette", intensity: 0.6, duration: 10 }]);
			expect(storeScreenEffect.activeCount).toBe(1);
			expect(storeScreenEffect.values.grain).toBe(0);
			// The surviving key kept its elapsed progress.
			expect(storeScreenEffect.values.vignette).toBeCloseTo(intensityAt(1, 10, 0.6), 5);

			storeScreenEffect.sync("affliction", []);
			expect(storeScreenEffect.activeCount).toBe(0);
			expectValuesZero();
		});

		it("restarts a key whose params changed and keeps the rest", () => {
			storeScreenEffect.sync("affliction", [
				{ kind: "vignette", intensity: 0.6, duration: 10 },
				{ kind: "grain", intensity: 0.25, duration: 10 }
			]);
			advance(4);

			storeScreenEffect.sync("affliction", [
				{ kind: "vignette", intensity: 0.9, duration: 10 },
				{ kind: "grain", intensity: 0.25, duration: 10 }
			]);
			expect(storeScreenEffect.activeCount).toBe(2);
			// The changed key is back at the envelope start; the other kept running.
			expect(storeScreenEffect.values.vignette).toBe(0);
			expect(storeScreenEffect.values.grain).toBeCloseTo(intensityAt(4, 10, 0.25), 5);

			advance(2);
			expect(storeScreenEffect.values.vignette).toBeCloseTo(intensityAt(2, 10, 0.9), 5);
		});

		it("never touches entries fired outside sync", () => {
			const beat = fireEffect({ kind: "vignette", intensity: 0.9, duration: 10 }, "beat");
			expect(beat).not.toBeNull();
			storeScreenEffect.sync("affliction", [{ kind: "grain", intensity: 0.25, duration: 10 }]);
			advance(1);

			// An empty sync cancels the affliction entry only.
			storeScreenEffect.sync("affliction", []);
			expect(storeScreenEffect.activeCount).toBe(1);
			expect(storeScreenEffect.values.vignette).toBeCloseTo(intensityAt(1, 10, 0.9), 5);
			expect(storeScreenEffect.values.grain).toBe(0);

			// A disappeared key that returns fires fresh; the beat still runs.
			storeScreenEffect.sync("affliction", [{ kind: "grain", intensity: 0.25, duration: 10 }]);
			expect(storeScreenEffect.activeCount).toBe(2);
			storeScreenEffect.cancel(beat!);
			expect(storeScreenEffect.activeCount).toBe(1);
			expect(storeScreenEffect.values.vignette).toBe(0);
		});

		it("a gate-close clear drops only the synced source and resets its keys", () => {
			fireEffect({ kind: "vignette", intensity: 0.9, duration: 10 }, "beat");
			storeScreenEffect.sync("affliction", [{ kind: "grain", intensity: 0.25, duration: 10 }]);
			advance(1);
			expect(storeScreenEffect.activeCount).toBe(2);

			storeScreenEffect.clear("affliction");
			expect(storeScreenEffect.activeCount).toBe(1);
			expect(storeScreenEffect.values.grain).toBe(0);
			expect(storeScreenEffect.values.vignette).toBeGreaterThan(0);

			// The gate reopened: the cleared writer's keys died with its entries,
			// so the same list is new again and re-fires from the envelope start.
			storeScreenEffect.sync("affliction", [{ kind: "grain", intensity: 0.25, duration: 10 }]);
			expect(storeScreenEffect.activeCount).toBe(2);
			expect(storeScreenEffect.values.grain).toBe(0);
			advance(0.5);
			expect(storeScreenEffect.values.grain).toBeGreaterThan(0);
		});

		it("is a no-op while a gate is engaged", () => {
			storeRenderSettings.screenEffects = false;
			storeScreenEffect.sync("affliction", [{ kind: "vignette", intensity: 0.6, duration: 10 }]);
			expect(storeScreenEffect.activeCount).toBe(0);
			expectValuesZero();
		});
	});
});
