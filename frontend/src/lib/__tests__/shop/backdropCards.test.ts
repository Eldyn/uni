import { describe, it, expect } from "vitest";
import { BACKDROP_CARD_COUNT, backdropCardPoses, wrapCard } from "$lib/shop/backdropCards";

const WIDTH = 1440;
const HEIGHT = 900;

function maxHalfDiagonal(size: Float32Array): number {
	let largest = 0;
	for (let index = 0; index < size.length; index += 2) {
		largest = Math.max(largest, Math.hypot(size[index], size[index + 1]));
	}
	return largest;
}

describe("backdropCardPoses", () => {
	it("returns one pose per card", () => {
		const poses = backdropCardPoses(0, WIDTH, HEIGHT);
		expect(poses.cards).toHaveLength(BACKDROP_CARD_COUNT * 4);
		expect(poses.motion).toHaveLength(BACKDROP_CARD_COUNT * 4);
		expect(poses.size).toHaveLength(BACKDROP_CARD_COUNT * 2);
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

	it("gives cards their own drift, spin and flip", () => {
		const first = backdropCardPoses(0, WIDTH, HEIGHT);
		const later = backdropCardPoses(10, WIDTH, HEIGHT);
		expect(first.cards[0]).not.toBe(later.cards[0]);

		const directions = new Set<string>();
		const flips = new Set<number>();
		for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
			const flip = first.motion[index * 4 + 3];
			expect(Math.abs(flip)).toBeLessThanOrEqual(1);
			flips.add(flip);
			directions.add(
				`${first.motion[index * 4].toFixed(3)},${first.motion[index * 4 + 1].toFixed(3)}`
			);
		}
		expect(flips.size).toBeGreaterThan(1);
		expect(directions.size).toBeGreaterThan(1);
	});

	it("keeps the card size positive and the card taller than wide", () => {
		const poses = backdropCardPoses(3, WIDTH, HEIGHT);
		for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
			expect(poses.size[index * 2]).toBeGreaterThan(0);
			expect(poses.size[index * 2 + 1]).toBeGreaterThan(poses.size[index * 2]);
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
