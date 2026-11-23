import { describe, it, expect } from "vitest";
import {
	BACKDROP_HOLE_ANCHOR_X_SHARE,
	BACKDROP_HOLE_ANCHOR_Y_SHARE,
	BACKDROP_HOLE_ASPECT,
	BACKDROP_HOLE_GLOW_RADIUS_FACTOR,
	BACKDROP_HOLE_PHASES,
	BACKDROP_HOLE_PULSE_PERIOD_S,
	BACKDROP_HOLE_SPIN_RAD_S,
	BACKDROP_HOLE_URL,
	backdropHoleState
} from "$lib/shop/backdropHole";

const WIDTH = 1440;
const HEIGHT = 900;

describe("backdropHoleState", () => {
	it("documents the focal sprite and the anchor", () => {
		expect(BACKDROP_HOLE_URL).toBe("/assets/cards/backdrop/black_hole.png");
		expect(BACKDROP_HOLE_ASPECT).toBeCloseTo(43 / 60);
		expect(BACKDROP_HOLE_ANCHOR_X_SHARE).toBe(0.72);
		expect(BACKDROP_HOLE_ANCHOR_Y_SHARE).toBe(0.36);
		expect(BACKDROP_HOLE_PHASES).toBe(8);
	});

	it("keeps the card at a fixed anchor with the back aspect", () => {
		const first = backdropHoleState(0, WIDTH, HEIGHT);
		const later = backdropHoleState(20, WIDTH, HEIGHT);
		expect(first.x).toBe(WIDTH * BACKDROP_HOLE_ANCHOR_X_SHARE);
		expect(first.y).toBe(HEIGHT * BACKDROP_HOLE_ANCHOR_Y_SHARE);
		expect(later.x).toBe(first.x);
		expect(later.y).toBe(first.y);
		expect(first.halfWidth / first.halfHeight).toBeCloseTo(BACKDROP_HOLE_ASPECT);
		expect(first.halfHeight).toBeGreaterThan(0);
	});

	it("spins slowly in plane", () => {
		const time = 5;
		const state = backdropHoleState(time, WIDTH, HEIGHT);
		const angle = time * BACKDROP_HOLE_SPIN_RAD_S;
		expect(state.cos).toBeCloseTo(Math.cos(angle));
		expect(state.sin).toBeCloseTo(Math.sin(angle));
	});

	it("steps a broad diffuse glow through eight quantized phases", () => {
		const radii = new Set<string>();
		const strengths = new Set<number>();
		for (let phase = 0; phase < BACKDROP_HOLE_PHASES; phase += 1) {
			const time = (phase * BACKDROP_HOLE_PULSE_PERIOD_S) / BACKDROP_HOLE_PHASES + 0.01;
			const state = backdropHoleState(time, WIDTH, HEIGHT);
			expect(state.phaseIndex).toBe(phase);
			expect(state.pulse).toBeCloseTo(phase / BACKDROP_HOLE_PHASES);
			expect(state.glowRadius / state.halfHeight).toBeGreaterThanOrEqual(
				BACKDROP_HOLE_GLOW_RADIUS_FACTOR
			);
			expect(state.glowRadius / state.halfHeight).toBeLessThanOrEqual(
				BACKDROP_HOLE_GLOW_RADIUS_FACTOR + 0.08
			);
			expect(state.glowStrength).toBeGreaterThan(0);
			radii.add(state.glowRadius.toFixed(3));
			strengths.add(state.glowStrength);
		}
		expect(radii.size).toBe(BACKDROP_HOLE_PHASES);
		expect(strengths.size).toBeGreaterThanOrEqual(4);
	});

	it("wraps the pulse back to phase zero after a period", () => {
		const start = backdropHoleState(0.01, WIDTH, HEIGHT);
		const wrapped = backdropHoleState(BACKDROP_HOLE_PULSE_PERIOD_S + 0.01, WIDTH, HEIGHT);
		expect(wrapped.phaseIndex).toBe(start.phaseIndex);
		expect(wrapped.glowRadius).toBeCloseTo(start.glowRadius);
		expect(wrapped.glowStrength).toBeCloseTo(start.glowStrength);
	});

	it("is deterministic and finite", () => {
		expect(backdropHoleState(7.5, WIDTH, HEIGHT)).toEqual(backdropHoleState(7.5, WIDTH, HEIGHT));
		for (const state of [
			backdropHoleState(0, 0, 0),
			backdropHoleState(Number.NaN, Number.NaN, Number.NaN),
			backdropHoleState(0, 1, 1)
		]) {
			for (const value of Object.values(state)) expect(Number.isFinite(value)).toBe(true);
		}
	});
});
