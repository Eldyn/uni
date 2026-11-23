import { describe, it, expect } from "vitest";
import {
	BACKDROP_HOLE_ANCHOR_X_SHARE,
	BACKDROP_HOLE_ANCHOR_Y_SHARE,
	BACKDROP_HOLE_ASPECT,
	BACKDROP_HOLE_CORE_SHARE,
	BACKDROP_HOLE_DRIFT_X_SHARE,
	BACKDROP_HOLE_DRIFT_Y_SHARE,
	BACKDROP_HOLE_GLOW_RADIUS_FACTOR,
	BACKDROP_HOLE_PHASES,
	BACKDROP_HOLE_PULL_RADIUS_SHARE,
	BACKDROP_HOLE_PULL_SHARE,
	BACKDROP_HOLE_PULSE_PERIOD_S,
	BACKDROP_HOLE_SPIN_RAD_S,
	BACKDROP_HOLE_URL,
	backdropHolePull,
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

	it("drifts around its anchor on a bounded Lissajous path", () => {
		const anchorX = WIDTH * BACKDROP_HOLE_ANCHOR_X_SHARE;
		const anchorY = HEIGHT * BACKDROP_HOLE_ANCHOR_Y_SHARE;
		const driftX = WIDTH * BACKDROP_HOLE_DRIFT_X_SHARE;
		const driftY = HEIGHT * BACKDROP_HOLE_DRIFT_Y_SHARE;
		for (const time of [0, 3, 9, 17, 26, 40]) {
			const state = backdropHoleState(time, WIDTH, HEIGHT);
			expect(state.x).toBeGreaterThanOrEqual(anchorX - driftX - 1e-9);
			expect(state.x).toBeLessThanOrEqual(anchorX + driftX + 1e-9);
			expect(state.y).toBeGreaterThanOrEqual(anchorY - driftY - 1e-9);
			expect(state.y).toBeLessThanOrEqual(anchorY + driftY + 1e-9);
			expect(state.halfWidth / state.halfHeight).toBeCloseTo(BACKDROP_HOLE_ASPECT);
		}
		const early = backdropHoleState(5, WIDTH, HEIGHT);
		const later = backdropHoleState(5 + 1 / 12, WIDTH, HEIGHT);
		expect(Math.hypot(later.x - early.x, later.y - early.y)).toBeLessThan(3);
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

	it("pulls harder when a card is closer inside the core, with no singularity", () => {
		const radius = 900 * BACKDROP_HOLE_PULL_RADIUS_SHARE;
		const core = radius * BACKDROP_HOLE_CORE_SHARE;
		const atCore = backdropHolePull(core, 900);
		const atRadius = backdropHolePull(radius, 900);
		const far = backdropHolePull(radius * 3, 900);
		expect(backdropHolePull(0, 900)).toBe(0);
		expect(atCore).toBeGreaterThan(atRadius);
		expect(atRadius).toBeCloseTo((900 * BACKDROP_HOLE_PULL_SHARE) / 2);
		expect(far).toBeLessThan(atRadius);
		expect(far).toBeGreaterThan(0);
		for (let distance = core; distance <= radius * 3; distance += radius / 8) {
			expect(backdropHolePull(distance + radius / 8, 900)).toBeLessThanOrEqual(
				backdropHolePull(distance, 900)
			);
		}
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
