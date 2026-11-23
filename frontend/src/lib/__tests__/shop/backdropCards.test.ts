import { describe, it, expect } from "vitest";
import {
	BACKDROP_CARD_COUNT,
	BACKDROP_FLOW_CURVE_MAX_SHARE,
	backdropCardFace,
	backdropCardPoses,
	wrapCard
} from "$lib/shop/backdropCards";
import { BACKDROP_FACE_COUNT } from "$lib/shop/cardFaceAtlas";

const WIDTH = 1440;
const HEIGHT = 900;
const SHORT_SIDE = Math.min(WIDTH, HEIGHT);

function maxHalfDiagonal(size: Float32Array): number {
	let largest = 0;
	for (let index = 0; index < size.length; index += 4) {
		largest = Math.max(largest, Math.hypot(size[index], size[index + 1]));
	}
	return largest;
}

/** Unwraps a wrapped series so a torus jump becomes a continuous step. */
function unwrapSeries(values: number[], span: number): number[] {
	const result = [values[0]];
	for (let index = 1; index < values.length; index += 1) {
		let value = values[index];
		while (value - result[index - 1] > span / 2) value -= span;
		while (value - result[index - 1] < -span / 2) value += span;
		result.push(value);
	}
	return result;
}

/** Least-squares travel direction and the largest perpendicular residual. */
function fitLane(series: { x: number; y: number }[]): {
	angle: number;
	residual: number;
} {
	const count = series.length;
	const meanX = series.reduce((sum, point) => sum + point.x, 0) / count;
	const meanY = series.reduce((sum, point) => sum + point.y, 0) / count;
	let sxx = 0;
	let syy = 0;
	let sxy = 0;
	for (const point of series) {
		const dx = point.x - meanX;
		const dy = point.y - meanY;
		sxx += dx * dx;
		syy += dy * dy;
		sxy += dx * dy;
	}
	const angle = 0.5 * Math.atan2(2 * sxy, sxx - syy);
	const alongX = Math.cos(angle);
	const alongY = Math.sin(angle);
	let residual = 0;
	for (const point of series) {
		const dx = point.x - meanX;
		const dy = point.y - meanY;
		residual = Math.max(residual, Math.abs(dx * alongY - dy * alongX));
	}
	return { angle, residual };
}

function laneFor(index: number, fromSeconds: number, toSeconds: number) {
	const margin = maxHalfDiagonal(backdropCardPoses(0, WIDTH, HEIGHT).size) + 8;
	const spanX = WIDTH + margin * 2;
	const spanY = HEIGHT + margin * 2;
	const points: { x: number; y: number }[] = [];
	const step = 0.25;
	for (let time = fromSeconds; time <= toSeconds; time += step) {
		const poses = backdropCardPoses(time, WIDTH, HEIGHT);
		points.push({
			x: poses.cards[index * 4],
			y: poses.cards[index * 4 + 1]
		});
	}
	const xs = unwrapSeries(
		points.map((point) => point.x),
		spanX
	);
	const ys = unwrapSeries(
		points.map((point) => point.y),
		spanY
	);
	return fitLane(xs.map((x, position) => ({ x, y: ys[position] })));
}

describe("backdropCardPoses", () => {
	it("returns one pose per card", () => {
		const poses = backdropCardPoses(0, WIDTH, HEIGHT);
		expect(poses.cards).toHaveLength(BACKDROP_CARD_COUNT * 4);
		expect(poses.motion).toHaveLength(BACKDROP_CARD_COUNT * 4);
		expect(poses.size).toHaveLength(BACKDROP_CARD_COUNT * 4);
	});

	it("is deterministic for the same time and size", () => {
		expect(Array.from(backdropCardPoses(7.5, WIDTH, HEIGHT).cards)).toEqual(
			Array.from(backdropCardPoses(7.5, WIDTH, HEIGHT).cards)
		);
	});

	it("keeps every value finite", () => {
		for (const time of [0, 12, 60, 600]) {
			const poses = backdropCardPoses(time, WIDTH, HEIGHT);
			for (const value of [...poses.cards, ...poses.motion, ...poses.size]) {
				expect(Number.isFinite(value)).toBe(true);
			}
		}
	});

	it("wraps a drifting card outside the pane before it reappears", () => {
		const margin = maxHalfDiagonal(backdropCardPoses(0, WIDTH, HEIGHT).size) + 8;
		for (const time of [0, 60, 600, 3600]) {
			const poses = backdropCardPoses(time, WIDTH, HEIGHT);
			for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
				const x = poses.cards[index * 4];
				const y = poses.cards[index * 4 + 1];
				expect(x).toBeGreaterThanOrEqual(-margin);
				expect(x).toBeLessThanOrEqual(WIDTH + margin);
				expect(y).toBeGreaterThanOrEqual(-margin);
				expect(y).toBeLessThanOrEqual(HEIGHT + margin);
			}
		}
	});

	it("travels straight-ish lanes with a bounded lateral curve", () => {
		const bound = BACKDROP_FLOW_CURVE_MAX_SHARE * SHORT_SIDE + 1.5;
		for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
			const lane = laneFor(index, 0, 18);
			expect(lane.residual).toBeLessThanOrEqual(bound);
		}
		const first = laneFor(0, 0, 40);
		expect(first.residual).toBeGreaterThan(0.3);
	});

	it("keeps one travel direction per card over time", () => {
		const early = laneFor(0, 0, 20).angle;
		const late = laneFor(0, 20, 40).angle;
		const delta = Math.atan2(Math.sin(late - early), Math.cos(late - early));
		expect(Math.abs(delta)).toBeLessThan(0.02);
	});

	it("has no angle jumps between consecutive 12 fps samples", () => {
		let previous: number | null = null;
		let travelled = 0;
		for (let frame = 0; frame <= 12 * 30; frame += 1) {
			const poses = backdropCardPoses(frame / 12, WIDTH, HEIGHT);
			const angle = Math.atan2(poses.cards[3], poses.cards[2]);
			if (previous !== null) {
				const delta = Math.atan2(Math.sin(angle - previous), Math.cos(angle - previous));
				expect(Math.abs(delta)).toBeLessThan(0.04);
				travelled += Math.abs(delta);
			}
			previous = angle;
		}
		// INFO: the wobble total is a few radians; a free spin would be far more.
		expect(travelled).toBeLessThan(8);
	});

	it("keeps the flip and removes the free spin", () => {
		const poses = backdropCardPoses(0, WIDTH, HEIGHT);
		const later = backdropCardPoses(1, WIDTH, HEIGHT);
		const flips = new Set<number>();
		for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
			const flip = poses.motion[index * 4 + 3];
			expect(Math.abs(flip)).toBeLessThanOrEqual(1);
			flips.add(flip);
			expect(poses.cards[index * 4]).not.toBe(later.cards[index * 4]);
		}
		expect(flips.size).toBeGreaterThan(1);
	});

	it("gives each card a deterministic face value", () => {
		const faces = new Set<number>();
		for (let respawn = 0; respawn < 12; respawn += 1) {
			const face = backdropCardFace(3, respawn);
			expect(face).toBe(backdropCardFace(3, respawn));
			expect(Number.isInteger(face)).toBe(true);
			expect(face).toBeGreaterThanOrEqual(0);
			expect(face).toBeLessThan(BACKDROP_FACE_COUNT);
			faces.add(face);
		}
		expect(faces.size).toBeGreaterThan(1);
	});

	it("writes the face value into each card pose", () => {
		const poses = backdropCardPoses(12, WIDTH, HEIGHT);
		for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
			const face = poses.size[index * 4 + 2];
			expect(Number.isInteger(face)).toBe(true);
			expect(face).toBeGreaterThanOrEqual(0);
			expect(face).toBeLessThan(BACKDROP_FACE_COUNT);
			expect(poses.size[index * 4 + 3]).toBe(0);
		}
	});

	it("keeps the card size positive and the card taller than wide", () => {
		const poses = backdropCardPoses(3, WIDTH, HEIGHT);
		for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
			expect(poses.size[index * 4]).toBeGreaterThan(0);
			expect(poses.size[index * 4 + 1]).toBeGreaterThan(poses.size[index * 4]);
		}
	});

	it("stays finite on a collapsed or invalid pane", () => {
		for (const poses of [
			backdropCardPoses(0, 0, 0),
			backdropCardPoses(Number.NaN, Number.NaN, Number.NaN),
			backdropCardPoses(0, 1, 1)
		]) {
			for (const value of [...poses.cards, ...poses.motion, ...poses.size]) {
				expect(Number.isFinite(value)).toBe(true);
			}
		}
	});

	it("wraps negative and oversized values into range", () => {
		expect(wrapCard(-1, 0, 10)).toBe(9);
		expect(wrapCard(11, 0, 10)).toBe(1);
		expect(wrapCard(4, 0, 10)).toBe(4);
	});
});
