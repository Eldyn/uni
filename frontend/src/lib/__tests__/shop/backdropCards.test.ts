import { describe, it, expect } from "vitest";
import {
	BACKDROP_CARD_ASPECT,
	BACKDROP_CARD_COUNT,
	BACKDROP_TRAIL_ENABLED,
	BACKDROP_FLOW_WOBBLE_MAX_RAD,
	BACKDROP_ORBIT_MINOR_MIN_RATIO,
	BACKDROP_ORBIT_SPEED_MAX_SHARE,
	BACKDROP_CARD_EDGE_PX,
	BACKDROP_ORBIT_SPEED_MIN_SHARE,
	BACKDROP_POLE_COUNT,
	BACKDROP_TRAIL_LAG_S,
	BACKDROP_TRAIL_SAMPLES,
	backdropCardFace,
	backdropCardMotion,
	backdropCardOrbit,
	backdropCardPoses,
	backdropOrbitUniforms,
	backdropPoles,
	backdropTrailPoses,
	backdropWrapMargin,
	wrapCard
} from "$lib/shop/backdropCards";
import { BACKDROP_FACE_DEFAULT_COUNT } from "$lib/shop/cardFaceAtlas";
import {
	BACKDROP_HOLE_CORE_SHARE,
	BACKDROP_HOLE_PULL_RADIUS_SHARE,
	backdropHolePull,
	backdropHoleState
} from "$lib/shop/backdropHole";

const WIDTH = 1440;
const HEIGHT = 900;
const SHORT_SIDE = Math.min(WIDTH, HEIGHT);

function angleDelta(first: number, second: number): number {
	return Math.atan2(Math.sin(second - first), Math.cos(second - first));
}

function orbitDistance(index: number, time: number): number {
	const orbit = backdropCardOrbit(index, WIDTH, HEIGHT);
	const motion = backdropCardMotion(index, time, WIDTH, HEIGHT);
	const pole = backdropPoles(time, WIDTH, HEIGHT)[orbit.poleIndex];
	return Math.hypot(motion.x - pole.x, motion.y - pole.y);
}

describe("magnetic poles", () => {
	it("places a deterministic set of poles", () => {
		const first = backdropPoles(5.5, WIDTH, HEIGHT);
		expect(first).toHaveLength(BACKDROP_POLE_COUNT);
		expect(first).toEqual(backdropPoles(5.5, WIDTH, HEIGHT));
		for (const pole of first) {
			expect(Number.isFinite(pole.x)).toBe(true);
			expect(Number.isFinite(pole.y)).toBe(true);
			expect(pole.x).toBeGreaterThan(-WIDTH * 0.1);
			expect(pole.x).toBeLessThan(WIDTH * 1.1);
			expect(pole.y).toBeGreaterThan(-HEIGHT * 0.1);
			expect(pole.y).toBeLessThan(HEIGHT * 1.1);
		}
	});

	it("drifts the poles slowly without jumps", () => {
		const early = backdropPoles(0, WIDTH, HEIGHT);
		const late = backdropPoles(1, WIDTH, HEIGHT);
		for (let index = 0; index < BACKDROP_POLE_COUNT; index += 1) {
			const step = Math.hypot(late[index].x - early[index].x, late[index].y - early[index].y);
			expect(step).toBeGreaterThan(0);
			expect(step).toBeLessThan(SHORT_SIDE * 0.02);
		}
	});
});

describe("backdropCardOrbit", () => {
	it("gives every card a wide, mildly elliptical orbit", () => {
		for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
			const orbit = backdropCardOrbit(index, WIDTH, HEIGHT);
			expect(orbit.major).toBeGreaterThan(orbit.minor);
			expect(orbit.minor / orbit.major).toBeGreaterThanOrEqual(
				BACKDROP_ORBIT_MINOR_MIN_RATIO - 1e-12
			);
			expect(orbit.major / SHORT_SIDE).toBeGreaterThanOrEqual(0.42);
			expect(orbit.speed / SHORT_SIDE).toBeGreaterThanOrEqual(
				BACKDROP_ORBIT_SPEED_MIN_SHARE - 1e-12
			);
			expect(orbit.speed / SHORT_SIDE).toBeLessThanOrEqual(BACKDROP_ORBIT_SPEED_MAX_SHARE + 1e-12);
		}
	});

	it("is deterministic per card", () => {
		expect(backdropCardOrbit(3, WIDTH, HEIGHT)).toEqual(backdropCardOrbit(3, WIDTH, HEIGHT));
	});

	it("keeps each card on its ellipse at a near-constant pole distance", () => {
		const sampleTimes = [0, 3, 7, 15, 24];
		for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
			const orbit = backdropCardOrbit(index, WIDTH, HEIGHT);
			const distances: number[] = [];
			for (const time of sampleTimes) {
				const motion = backdropCardMotion(index, time, WIDTH, HEIGHT, false);
				const pole = backdropPoles(time, WIDTH, HEIGHT)[orbit.poleIndex];
				const dx = motion.x - pole.x;
				const dy = motion.y - pole.y;
				const normalized = (dx / orbit.major) ** 2 + (dy / orbit.minor) ** 2;
				expect(normalized).toBeCloseTo(1, 6);
				distances.push(Math.hypot(dx, dy));
			}
			const mean = distances.reduce((sum, value) => sum + value, 0) / distances.length;
			for (const distance of distances) {
				expect(distance).toBeGreaterThanOrEqual(orbit.minor * 0.99);
				expect(distance).toBeLessThanOrEqual(orbit.major * 1.01);
				expect(Math.abs(distance - mean) / mean).toBeLessThanOrEqual(0.13);
			}
		}
	});

	it("bends cards toward the hole with a bounded pull", () => {
		for (const index of [0, 3, 7]) {
			const free = backdropCardMotion(index, 6, WIDTH, HEIGHT, false);
			const bent = backdropCardMotion(index, 6, WIDTH, HEIGHT);
			const hole = backdropHoleState(6, WIDTH, HEIGHT);
			const displacement = Math.hypot(bent.x - free.x, bent.y - free.y);
			const radius = SHORT_SIDE * BACKDROP_HOLE_PULL_RADIUS_SHARE;
			const maximum =
				backdropHolePull(radius * BACKDROP_HOLE_CORE_SHARE, SHORT_SIDE) * Math.hypot(1, 0.2);
			expect(displacement).toBeLessThanOrEqual(maximum + 1e-9);
			expect(Math.hypot(hole.x - bent.x, hole.y - bent.y)).toBeLessThanOrEqual(
				Math.hypot(hole.x - free.x, hole.y - free.y) + 1e-9
			);
		}
	});

	it("moves every card at the new magnetic-field speed", () => {
		for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
			for (const time of [1, 5, 9, 13]) {
				const motion = backdropCardMotion(index, time, WIDTH, HEIGHT);
				const speed = Math.hypot(motion.vx, motion.vy) / SHORT_SIDE;
				expect(speed).toBeGreaterThan(0.05);
				expect(speed).toBeLessThan(0.18);
			}
			const orbit = backdropCardOrbit(index, WIDTH, HEIGHT);
			expect(orbit.speed / SHORT_SIDE).toBeGreaterThanOrEqual(
				BACKDROP_ORBIT_SPEED_MIN_SHARE - 1e-12
			);
		}
	});
});

describe("backdropCardMotion", () => {
	it("is deterministic and finite", () => {
		const first = backdropCardMotion(3, 12, WIDTH, HEIGHT);
		expect(first).toEqual(backdropCardMotion(3, 12, WIDTH, HEIGHT));
		for (const value of Object.values(first)) expect(Number.isFinite(value)).toBe(true);
	});

	it("follows the arc tangent with only the small wobble", () => {
		for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
			const orbit = backdropCardOrbit(index, WIDTH, HEIGHT);
			const motion = backdropCardMotion(index, 5.5, WIDTH, HEIGHT);
			const pole = backdropPoles(5.5, WIDTH, HEIGHT)[orbit.poleIndex];
			const tangent = Math.atan2(motion.vy - pole.vy, motion.vx - pole.vx);
			expect(Math.abs(angleDelta(tangent, motion.angle))).toBeLessThanOrEqual(
				BACKDROP_FLOW_WOBBLE_MAX_RAD + 1e-9
			);
		}
	});

	it("never jumps or stops between 30 fps samples", () => {
		for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
			let previousPosition: { x: number; y: number } | null = null;
			let previousAngle: number | null = null;
			for (let frame = 0; frame <= 30 * 60; frame += 1) {
				const motion = backdropCardMotion(index, frame / 30, WIDTH, HEIGHT);
				if (previousPosition && previousAngle !== null) {
					const step = Math.hypot(motion.x - previousPosition.x, motion.y - previousPosition.y);
					expect(step).toBeGreaterThan(0);
					expect(step).toBeLessThan(20);
					expect(Math.abs(angleDelta(previousAngle, motion.angle))).toBeLessThan(0.1);
				}
				previousPosition = { x: motion.x, y: motion.y };
				previousAngle = motion.angle;
			}
		}
	});
});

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

	it("wraps the analytic position onto the pane", () => {
		const margin = backdropWrapMargin(WIDTH, HEIGHT);
		for (const time of [0, 12, 60]) {
			const poses = backdropCardPoses(time, WIDTH, HEIGHT);
			for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
				const motion = backdropCardMotion(index, time, WIDTH, HEIGHT);
				expect(poses.cards[index * 4]).toBeCloseTo(wrapCard(motion.x, -margin, WIDTH + margin), 2);
				expect(poses.cards[index * 4 + 1]).toBeCloseTo(
					wrapCard(motion.y, -margin, HEIGHT + margin),
					2
				);
			}
		}
	});

	it("keeps every wrapped centre in the torus", () => {
		const margin = backdropWrapMargin(WIDTH, HEIGHT);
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

	it("keeps every value finite", () => {
		for (const time of [0, 12, 60, 600]) {
			const poses = backdropCardPoses(time, WIDTH, HEIGHT);
			for (const value of [...poses.cards, ...poses.motion, ...poses.size]) {
				expect(Number.isFinite(value)).toBe(true);
			}
		}
	});

	it("keeps the independent flip and removes free spin", () => {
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

	it("gives each card a deterministic face value per respawn", () => {
		const faces = new Set<number>();
		for (let respawn = 0; respawn < 20; respawn += 1) {
			const face = backdropCardFace(3, respawn);
			expect(face).toBe(backdropCardFace(3, respawn));
			expect(Number.isInteger(face)).toBe(true);
			expect(face).toBeGreaterThanOrEqual(0);
			expect(face).toBeLessThan(BACKDROP_FACE_DEFAULT_COUNT);
			faces.add(face);
		}
		expect(faces.size).toBeGreaterThan(1);
	});

	it("spans the 15 committed cells and any custom count", () => {
		for (const count of [15, 10]) {
			const faces = new Set<number>();
			for (let respawn = 0; respawn < 40; respawn += 1) {
				const face = backdropCardFace(3, respawn, count);
				expect(face).toBeGreaterThanOrEqual(0);
				expect(face).toBeLessThan(count);
				faces.add(face);
			}
			expect(faces.size).toBeGreaterThan(1);
		}
		const poses = backdropCardPoses(12, WIDTH, HEIGHT, 10);
		for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
			expect(poses.size[index * 4 + 2]).toBeLessThan(10);
		}
	});

	it("writes the face value into each card pose", () => {
		const poses = backdropCardPoses(12, WIDTH, HEIGHT);
		for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
			const face = poses.size[index * 4 + 2];
			expect(Number.isInteger(face)).toBe(true);
			expect(face).toBeGreaterThanOrEqual(0);
			expect(face).toBeLessThan(BACKDROP_FACE_DEFAULT_COUNT);
			expect(poses.size[index * 4 + 3]).toBeGreaterThan(0);
		}
	});

	it("uses the full 86x120 card cell aspect", () => {
		expect(BACKDROP_CARD_ASPECT).toBeCloseTo(43 / 60);
		const poses = backdropCardPoses(3, WIDTH, HEIGHT);
		for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
			const ratio = poses.size[index * 4] / poses.size[index * 4 + 1];
			expect(ratio).toBeCloseTo(BACKDROP_CARD_ASPECT);
		}
	});

	it("keeps the motion smear disabled", () => {
		expect(BACKDROP_TRAIL_ENABLED).toBe(false);
	});

	it("packs one field-line ellipse per pole", () => {
		const orbits = backdropOrbitUniforms(5, WIDTH, HEIGHT);
		expect(orbits).toHaveLength(BACKDROP_POLE_COUNT * 4);
		const poles = backdropPoles(5, WIDTH, HEIGHT);
		for (let poleIndex = 0; poleIndex < BACKDROP_POLE_COUNT; poleIndex += 1) {
			const representative = Array.from({ length: BACKDROP_CARD_COUNT }, (_, index) =>
				backdropCardOrbit(index, WIDTH, HEIGHT)
			).find((orbit) => orbit.poleIndex === poleIndex);
			expect(representative).toBeTruthy();
			expect(orbits[poleIndex * 4]).toBeCloseTo(poles[poleIndex].x);
			expect(orbits[poleIndex * 4 + 1]).toBeCloseTo(poles[poleIndex].y);
			expect(orbits[poleIndex * 4 + 2]).toBeCloseTo(representative!.major);
			expect(orbits[poleIndex * 4 + 3]).toBeCloseTo(representative!.minor);
		}
	});

	it("keeps the card size positive and the card taller than wide", () => {
		const poses = backdropCardPoses(3, WIDTH, HEIGHT);
		for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
			expect(poses.size[index * 4]).toBeGreaterThan(0);
			expect(poses.size[index * 4 + 1]).toBeGreaterThan(poses.size[index * 4]);
		}
	});

	it("gives every card a solid edge half-width that never collapses", () => {
		const poses = backdropCardPoses(3, WIDTH, HEIGHT);
		const reference = (BACKDROP_CARD_EDGE_PX * SHORT_SIDE) / 900;
		for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
			const halfWidth = poses.size[index * 4];
			const edge = poses.size[index * 4 + 3];
			expect(edge).toBeGreaterThanOrEqual(reference - 1e-9);
			expect(edge).toBeLessThan(halfWidth);
			// INFO: at 90 degrees the slab is still two edge widths wide.
			expect(edge * 2).toBeGreaterThanOrEqual(BACKDROP_CARD_EDGE_PX * 2 - 1e-9);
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

describe("backdropTrailPoses", () => {
	it("samples the same pose function one to four frames back", () => {
		const trail = backdropTrailPoses(12, WIDTH, HEIGHT);
		expect(trail).toHaveLength(BACKDROP_TRAIL_SAMPLES * BACKDROP_CARD_COUNT * 4);
		for (let lag = 1; lag <= BACKDROP_TRAIL_SAMPLES; lag += 1) {
			const poses = backdropCardPoses(12 - lag * BACKDROP_TRAIL_LAG_S, WIDTH, HEIGHT);
			for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
				const destination = ((lag - 1) * BACKDROP_CARD_COUNT + index) * 4;
				const source = index * 4;
				expect(trail[destination]).toBe(poses.cards[source]);
				expect(trail[destination + 1]).toBe(poses.cards[source + 1]);
				expect(trail[destination + 2]).toBe(poses.cards[source + 2]);
				expect(trail[destination + 3]).toBe(poses.cards[source + 3]);
			}
		}
	});

	it("keeps the samples distinct", () => {
		const trail = backdropTrailPoses(12, WIDTH, HEIGHT);
		const stride = BACKDROP_CARD_COUNT * 4;
		expect(trail[0]).not.toBe(trail[stride]);
	});
});
