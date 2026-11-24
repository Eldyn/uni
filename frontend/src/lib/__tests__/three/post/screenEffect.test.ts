import { afterEach, describe, expect, it, vi } from "vitest";
import {
	SCREEN_EFFECT_DEFAULTS,
	SCREEN_EFFECT_KINDS,
	SCREEN_EFFECT_LIMITS,
	effectPassParams,
	intensityAt,
	parseScreenEffect
} from "$components/game/three/post/screenEffect";

afterEach(() => {
	vi.restoreAllMocks();
	vi.resetModules();
});

describe("SCREEN_EFFECT_KINDS", () => {
	it("lists exactly the four kinds in spelling", () => {
		expect(SCREEN_EFFECT_KINDS).toEqual(["vignette", "chromatic", "grain", "blur"]);
	});
});

describe("parseScreenEffect", () => {
	it("applies the per-kind defaults when optional numbers are missing", () => {
		for (const kind of SCREEN_EFFECT_KINDS) {
			expect(parseScreenEffect({ effect: kind })).toEqual({
				kind,
				...SCREEN_EFFECT_DEFAULTS[kind]
			});
		}
	});

	it("keeps in-range values as given", () => {
		expect(parseScreenEffect({ effect: "blur", intensity: 0.8, duration: 2 })).toEqual({
			kind: "blur",
			intensity: 0.8,
			duration: 2
		});
	});

	it("clamps out-of-range numbers to the limits", () => {
		expect(parseScreenEffect({ effect: "grain", intensity: 5, duration: 99 })).toEqual({
			kind: "grain",
			intensity: SCREEN_EFFECT_LIMITS.intensity[1],
			duration: SCREEN_EFFECT_LIMITS.duration[1]
		});
		expect(parseScreenEffect({ effect: "grain", intensity: -2, duration: 0 })).toEqual({
			kind: "grain",
			intensity: SCREEN_EFFECT_LIMITS.intensity[0],
			duration: SCREEN_EFFECT_LIMITS.duration[0]
		});
	});

	it("falls back to the kind default for non-finite numbers", () => {
		expect(
			parseScreenEffect({ effect: "chromatic", intensity: Number.NaN, duration: Infinity })
		).toEqual({
			kind: "chromatic",
			...SCREEN_EFFECT_DEFAULTS.chromatic
		});
		expect(parseScreenEffect({ effect: "vignette", intensity: "0.9", duration: null })).toEqual({
			kind: "vignette",
			...SCREEN_EFFECT_DEFAULTS.vignette
		});
	});

	it("returns null for unknown kinds, aliases and missing effects", () => {
		expect(parseScreenEffect({ effect: "bloom" })).toBeNull();
		expect(parseScreenEffect({ effect: "Vignette" })).toBeNull();
		expect(parseScreenEffect({ effect: "blurred" })).toBeNull();
		expect(parseScreenEffect({ intensity: 0.5 })).toBeNull();
		expect(parseScreenEffect({ effect: 3 })).toBeNull();
	});

	it("returns null for non-record input", () => {
		expect(parseScreenEffect(null)).toBeNull();
		expect(parseScreenEffect(undefined)).toBeNull();
		expect(parseScreenEffect("grain")).toBeNull();
	});
});

describe("warnUnknownScreenEffect", () => {
	it("warns once per distinct name, including the raw name", async () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});
		const { warnUnknownScreenEffect } = await import("$components/game/three/post/screenEffect");

		warnUnknownScreenEffect({ effect: "bloom" });
		warnUnknownScreenEffect({ effect: "bloom" });
		warnUnknownScreenEffect({ effect: "sepia" });

		expect(warn).toHaveBeenCalledTimes(2);
		expect(warn.mock.calls[0][0]).toContain("bloom");
		expect(warn.mock.calls[1][0]).toContain("sepia");
	});
});

describe("intensityAt", () => {
	const duration = 0.6;

	it("is exactly zero at or before the start and at or after the end", () => {
		expect(intensityAt(0, duration, 1)).toBe(0);
		expect(intensityAt(-0.1, duration, 1)).toBe(0);
		expect(intensityAt(duration, duration, 1)).toBe(0);
		expect(intensityAt(duration + 1, duration, 1)).toBe(0);
	});

	it("ramps linearly through the attack window", () => {
		const attack = SCREEN_EFFECT_LIMITS.attack;
		expect(intensityAt(attack / 2, duration, 0.8)).toBeCloseTo(0.4);
	});

	it("reaches the peak during the hold window", () => {
		const midpoint = duration / 2;
		expect(intensityAt(midpoint, duration, 0.7)).toBeCloseTo(0.7);
	});

	it("ramps down linearly through the release window", () => {
		const releaseWindow = Math.min(SCREEN_EFFECT_LIMITS.release, duration / 3);
		expect(intensityAt(duration - releaseWindow / 2, duration, 0.8)).toBeCloseTo(0.4);
	});

	it("shortens attack and release for short durations", () => {
		const shortDuration = 0.3;
		expect(intensityAt(shortDuration / 3, shortDuration, 1)).toBeCloseTo(1);
		expect(intensityAt(shortDuration / 2, shortDuration, 1)).toBeCloseTo(1);
	});

	it("clamps the peak to 0..1 and the result to 0..1", () => {
		expect(intensityAt(duration / 2, duration, 3)).toBe(1);
		expect(intensityAt(duration / 2, duration, -1)).toBe(0);
	});
});

describe("effectPassParams", () => {
	it("maps vignette to darkness", () => {
		expect(effectPassParams("vignette", 0.6)).toEqual({ darkness: 0.6 });
	});

	it("maps chromatic to opposed offsets", () => {
		const params = effectPassParams("chromatic", 0.5);
		expect(params.offsetX).toBeCloseTo(0.002);
		expect(params.offsetY).toBeCloseTo(-0.002);
	});

	it("maps grain to opacity", () => {
		expect(effectPassParams("grain", 0.25)).toEqual({ opacity: 0.25 });
	});

	it("maps blur to an odd kernel size from 1 to 15", () => {
		expect(effectPassParams("blur", 0)).toEqual({ kernelSize: 1 });
		expect(effectPassParams("blur", 0.5)).toEqual({ kernelSize: 9 });
		expect(effectPassParams("blur", 1)).toEqual({ kernelSize: 15 });
		for (const intensity of [0.1, 0.33, 0.77]) {
			const { kernelSize } = effectPassParams("blur", intensity);
			expect(kernelSize % 2).toBe(1);
		}
	});
});
