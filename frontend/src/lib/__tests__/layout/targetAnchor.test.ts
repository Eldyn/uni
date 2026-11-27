import { describe, it, expect, vi } from "vitest";
import {
	resolveTargetSeat,
	targetSeatAnchor,
	targetSeatRotationDeg
} from "$components/game/layout/targetAnchor";
import type { BoardPlacement } from "$components/game/layout/boardPlacement";
import type { SeatPosition3D } from "$components/game/layout/seatLayout3D";

const placement: BoardPlacement = {
	mat: {} as never,
	handScale: 1,
	centerScale: 1,
	discardX: 2,
	discardZ: 3,
	localSeatZ: 5,
	localAvatarZ: 6,
	drawPileX: -3,
	drawPileZ: 5,
	drawPileScale: 1
};

const seats3D: SeatPosition3D[] = [
	{ x: 1.5, z: -2, rotationY: Math.PI / 4 },
	{ x: -1.5, z: -2, rotationY: -Math.PI / 4 }
];

// Alda is the local player; only Bo and Cy are mapped opponents.
const mappedOpponents = [{ player: { username: "Bo" } }, { player: { username: "Cy" } }];

describe("resolveTargetSeat", () => {
	it("returns a mapped opponent's own seat", () => {
		const reportUnknown = vi.fn();
		const res = resolveTargetSeat("Cy", mappedOpponents, seats3D, placement, "Alda", reportUnknown);
		expect(res.kind).toBe("opponent");
		if (res.kind === "opponent") expect(res.seat).toBe(seats3D[1]);
		expect(targetSeatAnchor(res)).toEqual([-1.5, 0, -2]);
		expect(targetSeatRotationDeg(res)).toBeCloseTo(-45, 5);
		expect(reportUnknown).not.toHaveBeenCalled();
	});

	it("lands the local player on the hand row without warning", () => {
		const reportUnknown = vi.fn();
		const res = resolveTargetSeat(
			"Alda",
			mappedOpponents,
			seats3D,
			placement,
			"Alda",
			reportUnknown
		);
		expect(res.kind).toBe("local");
		expect(targetSeatAnchor(res)).toEqual([0, 0, placement.localSeatZ]);
		expect(targetSeatRotationDeg(res)).toBe(0);
		expect(reportUnknown).not.toHaveBeenCalled();
	});

	it("falls back to the discard and warns for a genuinely unknown username", () => {
		const reportUnknown = vi.fn();
		const res = resolveTargetSeat(
			"Ghost",
			mappedOpponents,
			seats3D,
			placement,
			"Alda",
			reportUnknown
		);
		expect(res.kind).toBe("unknown");
		expect(targetSeatAnchor(res)).toEqual([placement.discardX, 0, placement.discardZ]);
		expect(targetSeatRotationDeg(res)).toBe(0);
		expect(reportUnknown).toHaveBeenCalledExactlyOnceWith("Ghost");
	});
});
