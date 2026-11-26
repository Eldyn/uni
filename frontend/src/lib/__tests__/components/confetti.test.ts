// The end-screen confetti model: seeded chips, the 12 fps clock, the arc the
// shader flies, the smear length and the palette parser.

import { describe, expect, it } from "vitest";
import {
	CONFETTI_FPS,
	CONFETTI_TUNING,
	confettiPositionAt,
	createConfetti,
	parseHexColour,
	quantizeTime,
	smearLength
} from "$components/game/popup/confetti";

describe("confetti", () => {
	it("throws the same chips for the same seed", () => {
		expect(createConfetti("win", 800, 600, 7)).toEqual(createConfetti("win", 800, 600, 7));
		expect(createConfetti("win", 800, 600, 7)).not.toEqual(createConfetti("win", 800, 600, 8));
	});

	it("keeps the loss variant calmer than the win", () => {
		const win = CONFETTI_TUNING.win;
		const lose = CONFETTI_TUNING.lose;
		expect(lose.count).toBeLessThan(win.count);
		expect(lose.smear).toBe(0);
		expect(win.smear).toBeGreaterThan(0);
		for (const chip of createConfetti("lose", 800, 600, 3)) {
			expect(chip.vy).toBeGreaterThan(0);
			expect(Math.abs(chip.vx)).toBeLessThanOrEqual(8);
		}
	});

	it("launches win chips up from the bottom corners on an arc", () => {
		const gravity = CONFETTI_TUNING.win.gravity;
		for (const chip of createConfetti("win", 800, 600, 11).slice(0, 20)) {
			expect(chip.y).toBeGreaterThan(600);
			expect(chip.vy).toBeLessThan(0);
			const apexTime = -chip.vy / gravity;
			const apex = confettiPositionAt(chip, gravity, chip.delay + apexTime)!;
			expect(apex.vy).toBeCloseTo(0);
			expect(apex.y).toBeLessThan(600 * 0.6);
			expect(apex.y).toBeGreaterThan(-20);
			const later = confettiPositionAt(chip, gravity, chip.delay + apexTime * 2)!;
			expect(later.y).toBeCloseTo(chip.y);
		}
	});

	it("hides a chip before its delay", () => {
		const [chip] = createConfetti("win", 800, 600, 1);
		expect(confettiPositionAt({ ...chip, delay: 1 }, 900, 0.5)).toBeNull();
	});

	it("steps the clock in whole 12 fps frames", () => {
		expect(CONFETTI_FPS).toBe(12);
		expect(quantizeTime(0.05)).toBe(0);
		expect(quantizeTime(0.09)).toBeCloseTo(1 / 12);
		expect(quantizeTime(-1)).toBe(0);
	});

	it("stretches fast chips into a capped smear", () => {
		expect(smearLength(4, 0, 1 / 12)).toBe(4);
		expect(smearLength(4, 120, 1 / 12)).toBe(14);
		expect(smearLength(4, 10_000, 1 / 12)).toBe(28);
		expect(smearLength(4, 500, 0)).toBe(4);
	});

	it("parses palette tokens", () => {
		expect(parseHexColour("#ff0000")).toEqual([1, 0, 0]);
		expect(parseHexColour(" #0f0")).toEqual([0, 1, 0]);
		expect(parseHexColour("var(--x)")).toEqual([0.6, 0.6, 0.6]);
	});
});
