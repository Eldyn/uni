import { describe, it, expect } from "vitest";
import {
	PARTICLE_EMITTER_DEFAULTS,
	PARTICLE_EMITTER_LIMITS,
	parseParticleEmitter,
	type ParticleEmitter
} from "$components/game/three/particles/particleEmitter";

const FULL: ParticleEmitter = {
	count: 40,
	lifetime: 1.2,
	speed: 6.5,
	spreadDeg: 45,
	gravity: -12,
	size: 0.2,
	color: "#12ab9f"
};

describe("parseParticleEmitter", () => {
	it("fills every field with the defaults for an empty object", () => {
		expect(parseParticleEmitter({})).toEqual(PARTICLE_EMITTER_DEFAULTS);
	});

	it("returns the accepted shape unchanged", () => {
		expect(parseParticleEmitter(FULL)).toEqual(FULL);
	});

	it("ignores unknown keys", () => {
		expect(parseParticleEmitter({ ...FULL, wobble: true })).toEqual(FULL);
	});

	it("rounds a fractional count", () => {
		expect(parseParticleEmitter({ count: 12.6 })?.count).toBe(13);
	});

	it("clamps the count into 1..256", () => {
		expect(parseParticleEmitter({ count: -5 })?.count).toBe(PARTICLE_EMITTER_LIMITS.countMin);
		expect(parseParticleEmitter({ count: 0 })?.count).toBe(PARTICLE_EMITTER_LIMITS.countMin);
		expect(parseParticleEmitter({ count: 10_000 })?.count).toBe(PARTICLE_EMITTER_LIMITS.countMax);
	});

	it("keeps the default count for NaN", () => {
		expect(parseParticleEmitter({ count: Number.NaN })?.count).toBe(
			PARTICLE_EMITTER_DEFAULTS.count
		);
	});

	it("keeps the default for every non-finite field", () => {
		const parsed = parseParticleEmitter({
			lifetime: Number.POSITIVE_INFINITY,
			speed: Number.NaN,
			spreadDeg: Number.NEGATIVE_INFINITY,
			gravity: Number.NaN,
			size: Number.NaN
		});
		expect(parsed).toEqual(PARTICLE_EMITTER_DEFAULTS);
	});

	it("keeps the default for a non-numeric field", () => {
		expect(parseParticleEmitter({ count: "lots", speed: null })?.count).toBe(
			PARTICLE_EMITTER_DEFAULTS.count
		);
	});

	it("keeps lifetime and size strictly positive", () => {
		const parsed = parseParticleEmitter({ lifetime: -2, size: -1 });
		expect(parsed?.lifetime).toBe(PARTICLE_EMITTER_LIMITS.lifetimeMin);
		expect(parsed?.size).toBe(PARTICLE_EMITTER_LIMITS.sizeMin);
		expect(parsed?.lifetime).toBeGreaterThan(0);
		expect(parsed?.size).toBeGreaterThan(0);
	});

	it("clamps speed to >= 0 and spreadDeg to 0..360", () => {
		expect(parseParticleEmitter({ speed: -3 })?.speed).toBe(0);
		expect(parseParticleEmitter({ spreadDeg: -90 })?.spreadDeg).toBe(0);
		expect(parseParticleEmitter({ spreadDeg: 500 })?.spreadDeg).toBe(360);
	});

	it("keeps an unbounded gravity value", () => {
		expect(parseParticleEmitter({ gravity: -42 })?.gravity).toBe(-42);
		expect(parseParticleEmitter({ gravity: 3 })?.gravity).toBe(3);
	});

	it("falls back to the default for an invalid color", () => {
		for (const color of ["red", "#fff", "#12345g", "#1234567", "", "  #ffffff"]) {
			expect(parseParticleEmitter({ color })?.color).toBe(PARTICLE_EMITTER_DEFAULTS.color);
		}
	});

	it("accepts #rrggbb and lowercases it", () => {
		expect(parseParticleEmitter({ color: "#AABBCC" })?.color).toBe("#aabbcc");
	});

	it("returns null for a non-object", () => {
		for (const raw of [null, undefined, 0, 42, "particles", true, [], [{}]]) {
			expect(parseParticleEmitter(raw)).toBeNull();
		}
	});

	it("never throws on hostile input", () => {
		const inputs: unknown[] = [
			null,
			{},
			{ count: {} },
			{ lifetime: [] },
			{ color: 123 },
			{ gravity: () => 1 },
			{ nested: { count: 3 } }
		];
		for (const raw of inputs) {
			expect(() => parseParticleEmitter(raw)).not.toThrow();
		}
	});
});
