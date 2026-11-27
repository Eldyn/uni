import { describe, it, expect, vi, afterEach } from "vitest";
import {
	ParticlePool,
	GOLDEN_ANGLE_RADIANS,
	particleHash01,
	colorToRgb,
	createSeededRandom,
	type Particle
} from "$components/game/three/particles/particlePool";
import {
	PARTICLE_EMITTER_DEFAULTS,
	type ParticleEmitter
} from "$components/game/three/particles/particleEmitter";

const ORIGIN = [1, 2, 3] as const;

function emitter(overrides: Partial<ParticleEmitter> = {}): ParticleEmitter {
	return { ...PARTICLE_EMITTER_DEFAULTS, ...overrides };
}

function liveSlots(pool: ParticlePool): Particle[] {
	return pool.slots.filter((particle) => particle.active);
}

/** The full simulation state, for byte-for-byte determinism comparisons. */
function snapshot(pool: ParticlePool): unknown[] {
	return liveSlots(pool).map((particle) => ({
		x: particle.x,
		y: particle.y,
		z: particle.z,
		vx: particle.vx,
		vy: particle.vy,
		vz: particle.vz,
		age: particle.age,
		life: particle.life,
		size: particle.size,
		gravity: particle.gravity,
		color: [particle.r, particle.g, particle.b],
		serial: particle.serial
	}));
}

afterEach(() => {
	vi.restoreAllMocks();
});

describe("createSeededRandom", () => {
	it("repeats the same sequence for the same seed", () => {
		const first = createSeededRandom(1234);
		const second = createSeededRandom(1234);
		for (let index = 0; index < 100; index++) {
			expect(first()).toBe(second());
		}
	});

	it("stays in [0, 1) and differs across seeds", () => {
		const values = Array.from({ length: 200 }, createSeededRandom(7));
		for (const value of values) {
			expect(value).toBeGreaterThanOrEqual(0);
			expect(value).toBeLessThan(1);
		}
		expect(createSeededRandom(7)()).not.toBe(createSeededRandom(8)());
	});
});

describe("ParticlePool.spawn", () => {
	it("allocates the requested count at the origin and reports it live", () => {
		const pool = new ParticlePool(64);
		const def = emitter({ count: 12, speed: 0, gravity: 0 });

		expect(pool.spawn(def, ORIGIN, createSeededRandom(1))).toBe(12);
		expect(pool.liveCount).toBe(12);
		for (const particle of liveSlots(pool)) {
			expect([particle.x, particle.y, particle.z]).toEqual([...ORIGIN]);
			expect(particle.age).toBe(0);
			expect(particle.life).toBe(def.lifetime);
			expect(particle.size).toBe(def.size);
			expect(particle.gravity).toBe(0);
		}
	});

	it("is deterministic for a given seed and differs for another seed", () => {
		const def = emitter({ count: 24, speed: 5, spreadDeg: 90 });
		const first = new ParticlePool(32);
		const second = new ParticlePool(32);
		const third = new ParticlePool(32);

		first.spawn(def, ORIGIN, createSeededRandom(42));
		second.spawn(def, ORIGIN, createSeededRandom(42));
		third.spawn(def, ORIGIN, createSeededRandom(43));

		expect(snapshot(first)).toEqual(snapshot(second));
		expect(snapshot(third)).not.toEqual(snapshot(first));
	});

	it("is deterministic without an explicit generator too", () => {
		const def = emitter({ count: 8 });
		const first = new ParticlePool(8);
		const second = new ParticlePool(8);

		first.spawn(def, ORIGIN);
		second.spawn(def, ORIGIN);

		expect(snapshot(first)).toEqual(snapshot(second));
	});

	it("never calls Math.random", () => {
		const random = vi.spyOn(Math, "random");
		const pool = new ParticlePool(32);
		const def = emitter({ count: 16 });

		pool.spawn(def, ORIGIN);
		pool.spawn(def, ORIGIN);
		pool.tick(0.016);
		pool.clear();

		expect(random).not.toHaveBeenCalled();
	});

	it("keeps every direction at the emitter speed and inside the cone", () => {
		const speed = 4;
		const pool = new ParticlePool(64);
		pool.spawn(emitter({ count: 64, speed, spreadDeg: 90 }), ORIGIN, createSeededRandom(5));

		const minimumY = Math.cos(Math.PI / 4);
		for (const particle of liveSlots(pool)) {
			expect(Math.hypot(particle.vx, particle.vy, particle.vz)).toBeCloseTo(speed, 10);
			expect(particle.vy).toBeGreaterThanOrEqual(minimumY * speed - 1e-9);
			expect(particle.vy).toBeLessThanOrEqual(speed + 1e-9);
		}
	});

	it("sends a zero-spread burst straight ahead", () => {
		const pool = new ParticlePool(8);
		pool.spawn(emitter({ count: 4, speed: 3, spreadDeg: 0 }), ORIGIN, createSeededRandom(9));

		for (const particle of liveSlots(pool)) {
			expect(particle.vx).toBeCloseTo(0, 12);
			expect(particle.vy).toBeCloseTo(3, 12);
			expect(particle.vz).toBeCloseTo(0, 12);
		}
	});

	it("spreads a full-sphere burst above and below the origin", () => {
		const pool = new ParticlePool(64);
		pool.spawn(emitter({ count: 64, speed: 1, spreadDeg: 360 }), ORIGIN, createSeededRandom(11));

		const vertical = liveSlots(pool).map((particle) => particle.vy);
		expect(Math.max(...vertical)).toBeGreaterThan(0);
		expect(Math.min(...vertical)).toBeLessThan(0);
	});

	it("spaces azimuths by the golden angle when the generator is pinned", () => {
		// A generator pinned at 0 leaves only the golden-angle term, so the
		// azimuth of each particle is directly checkable from its velocity.
		const pool = new ParticlePool(4);
		pool.spawn(emitter({ count: 4, speed: 1, spreadDeg: 360 }), ORIGIN, () => 0);

		const particles = liveSlots(pool);
		for (let index = 1; index < particles.length; index++) {
			const azimuth = Math.atan2(particles[index].vz, particles[index].vx);
			const expected = (index * GOLDEN_ANGLE_RADIANS) % (Math.PI * 2);
			const delta = Math.atan2(Math.sin(azimuth - expected), Math.cos(azimuth - expected));
			expect(delta).toBeCloseTo(0, 12);
		}
	});

	it("uses the authored tint and size", () => {
		const pool = new ParticlePool(4);
		pool.spawn(emitter({ count: 2, color: "#ff8000", size: 0.25 }), ORIGIN);

		for (const particle of liveSlots(pool)) {
			expect(particle.r).toBeCloseTo(1, 12);
			expect(particle.g).toBeCloseTo(128 / 255, 12);
			expect(particle.b).toBeCloseTo(0, 12);
			expect(particle.size).toBeCloseTo(0.25, 12);
		}
	});

	it("ignores a malformed origin component instead of storing NaN", () => {
		const pool = new ParticlePool(1);
		pool.spawn(emitter({ count: 1 }), [Number.NaN, 2, Number.POSITIVE_INFINITY]);

		const [particle] = liveSlots(pool);
		expect([particle.x, particle.y, particle.z]).toEqual([0, 2, 0]);
	});
});

describe("ParticlePool capacity", () => {
	it("floors the capacity and never spawns into a zero-capacity pool", () => {
		expect(new ParticlePool(4.9).capacity).toBe(4);
		expect(new ParticlePool(-3).capacity).toBe(0);

		const empty = new ParticlePool(0);
		expect(empty.spawn(emitter({ count: 10 }), ORIGIN)).toBe(0);
		expect(empty.liveCount).toBe(0);
	});

	it("clips a single burst larger than the whole capacity", () => {
		const pool = new ParticlePool(4);
		expect(pool.spawn(emitter({ count: 10 }), ORIGIN)).toBe(4);
		expect(pool.liveCount).toBe(4);
	});

	it("drops the oldest particles when a burst overflows the pool", () => {
		const pool = new ParticlePool(4);
		pool.spawn(emitter({ count: 3 }), ORIGIN, createSeededRandom(1));
		expect(liveSlots(pool).map((particle) => particle.serial)).toEqual([0, 1, 2]);

		pool.spawn(emitter({ count: 3 }), ORIGIN, createSeededRandom(2));

		const serials = liveSlots(pool)
			.map((particle) => particle.serial)
			.sort((left, right) => left - right);
		expect(serials).toEqual([2, 3, 4, 5]);
		expect(pool.liveCount).toBe(4);
	});

	it("keeps the newest particles across repeated overflow bursts", () => {
		const pool = new ParticlePool(2);
		for (let burst = 0; burst < 5; burst++) {
			pool.spawn(emitter({ count: 1 }), ORIGIN, createSeededRandom(burst));
		}

		const serials = liveSlots(pool).map((particle) => particle.serial);
		expect(serials.sort((left, right) => left - right)).toEqual([3, 4]);
	});
});

describe("ParticlePool.tick", () => {
	it("retires a particle when its lifetime is reached", () => {
		const pool = new ParticlePool(1);
		pool.spawn(emitter({ count: 1, lifetime: 0.5 }), ORIGIN);

		pool.tick(0.25);
		expect(pool.liveCount).toBe(1);

		pool.tick(0.25);
		expect(pool.liveCount).toBe(0);
		expect(liveSlots(pool)).toHaveLength(0);
	});

	it("applies gravity to velocity and then to position", () => {
		const pool = new ParticlePool(1);
		pool.spawn(emitter({ count: 1, speed: 0, gravity: -10, lifetime: 1 }), [0, 5, 0]);

		pool.tick(0.5);

		const [particle] = liveSlots(pool);
		expect(particle.vy).toBeCloseTo(-5, 12);
		expect(particle.y).toBeCloseTo(2.5, 12);
		expect(particle.age).toBeCloseTo(0.5, 12);
	});

	it("moves along the spawn velocity", () => {
		const pool = new ParticlePool(1);
		pool.spawn(emitter({ count: 1, speed: 4, spreadDeg: 0, gravity: 0 }), [0, 0, 0]);

		pool.tick(0.25);
		pool.tick(0.25);

		const [particle] = liveSlots(pool);
		expect(particle.y).toBeCloseTo(2, 12);
		expect(particle.x).toBeCloseTo(0, 12);
		expect(particle.z).toBeCloseTo(0, 12);
	});

	it("ignores non-positive or non-finite deltas", () => {
		const pool = new ParticlePool(1);
		pool.spawn(emitter({ count: 1, gravity: -10 }), ORIGIN);

		pool.tick(0);
		pool.tick(-1);
		pool.tick(Number.NaN);
		pool.tick(Number.POSITIVE_INFINITY);

		const [particle] = liveSlots(pool);
		expect(particle.age).toBe(0);
		expect([particle.x, particle.y, particle.z]).toEqual([...ORIGIN]);
	});
});

describe("ParticlePool.clear", () => {
	it("retires every particle and keeps spawning afterwards", () => {
		const pool = new ParticlePool(4);
		pool.spawn(emitter({ count: 4 }), ORIGIN);

		pool.clear();

		expect(pool.liveCount).toBe(0);
		expect(pool.slots.every((particle) => !particle.active)).toBe(true);

		pool.spawn(emitter({ count: 1 }), ORIGIN);
		expect(pool.liveCount).toBe(1);
		expect(liveSlots(pool)[0].serial).toBe(4);
	});

	it("is a no-op on an empty pool", () => {
		const pool = new ParticlePool(2);
		pool.clear();
		pool.clear();
		expect(pool.liveCount).toBe(0);
	});
});

describe("colorToRgb", () => {
	it("converts #rrggbb to 0..1 components", () => {
		expect(colorToRgb("#ff8000")).toEqual([1, 128 / 255, 0]);
		expect(colorToRgb("#000000")).toEqual([0, 0, 0]);
		expect(colorToRgb("#ffffff")).toEqual([1, 1, 1]);
	});

	it("falls back to white for a malformed tint", () => {
		expect(colorToRgb("red")).toEqual([1, 1, 1]);
		expect(colorToRgb("#fff")).toEqual([1, 1, 1]);
	});
});

describe("ParticlePool look fields", () => {
	it("keeps speed and size uniform without jitter", () => {
		const pool = new ParticlePool(16);
		pool.spawn(emitter({ count: 8, speed: 3, size: 0.2, spreadDeg: 0 }), ORIGIN, () => 0);
		for (const particle of liveSlots(pool)) {
			expect(Math.hypot(particle.vx, particle.vy, particle.vz)).toBeCloseTo(3, 9);
			expect(particle.size).toBe(0.2);
		}
	});

	it("varies speed and size by a stable hash, not extra generator draws", () => {
		const draws = { count: 0 };
		const rng = (): number => {
			draws.count++;
			return 0.5;
		};
		const pool = new ParticlePool(16);
		pool.spawn(
			emitter({ count: 8, speed: 4, size: 0.2, speedJitter: 0.5, sizeJitter: 0.5 }),
			ORIGIN,
			rng
		);
		expect(draws.count).toBe(8);
		const slots = liveSlots(pool);
		slots.forEach((particle, index) => {
			const speed = Math.hypot(particle.vx, particle.vy, particle.vz);
			expect(speed).toBeCloseTo(4 * (1 - 0.5 * particleHash01(index, 1)), 9);
			expect(particle.size).toBeCloseTo(0.2 * (1 - 0.5 * particleHash01(index, 2)), 9);
		});
		expect(new Set(slots.map((particle) => particle.size)).size).toBeGreaterThan(1);

		const again = new ParticlePool(16);
		again.spawn(
			emitter({ count: 8, speed: 4, size: 0.2, speedJitter: 0.5, sizeJitter: 0.5 }),
			ORIGIN,
			() => 0.5
		);
		expect(liveSlots(again).map((particle) => particle.vx)).toEqual(
			slots.map((particle) => particle.vx)
		);
	});

	it("decays velocity by exp(-drag * dt) after gravity", () => {
		const pool = new ParticlePool(1);
		pool.spawn(
			emitter({ count: 1, speed: 2, spreadDeg: 0, gravity: -1, drag: 3, lifetime: 5 }),
			[0, 0, 0],
			() => 0
		);
		pool.tick(0.1);
		const [particle] = liveSlots(pool);
		const decay = Math.exp(-0.3);
		expect(particle.vy).toBeCloseTo((2 - 0.1) * decay, 9);
		expect(particle.y).toBeCloseTo((2 - 0.1) * decay * 0.1, 9);
	});

	it("stores end colour, shape, additive and grow on the slot", () => {
		const pool = new ParticlePool(1);
		pool.spawn(
			emitter({
				count: 1,
				color: "#ffffff",
				colorEnd: "#000000",
				shape: "ring",
				additive: true,
				grow: 6
			}),
			ORIGIN
		);
		const [particle] = liveSlots(pool);
		expect([particle.r1, particle.g1, particle.b1]).toEqual([0, 0, 0]);
		expect(particle.shape).toBe(3);
		expect(particle.additive).toBe(1);
		expect(particle.grow).toBe(6);
	});

	it("clamps a hand-built grow and drag to the emitter limits", () => {
		const pool = new ParticlePool(1);
		pool.spawn(emitter({ count: 1, grow: 500, drag: 500 }), ORIGIN);
		const [particle] = liveSlots(pool);
		expect(particle.grow).toBe(20);
		expect(particle.drag).toBe(20);
	});

	it("defaults a hand-built burst to the plain dot look", () => {
		const pool = new ParticlePool(1);
		pool.spawn({ ...emitter({ color: "#00ff00" }), colorEnd: undefined }, ORIGIN);
		const [particle] = liveSlots(pool);
		expect([particle.r1, particle.g1, particle.b1]).toEqual([0, 1, 0]);
		expect(particle.shape).toBe(0);
		expect(particle.additive).toBe(0);
		expect(particle.drag).toBe(0);
		expect(particle.grow).toBe(1);
	});
});

describe("particleHash01", () => {
	it("is stable, in [0, 1) and differs by salt", () => {
		expect(particleHash01(3, 1)).toBe(particleHash01(3, 1));
		expect(particleHash01(3, 1)).not.toBe(particleHash01(3, 2));
		for (let index = 0; index < 64; index++) {
			const value = particleHash01(index, 1);
			expect(value).toBeGreaterThanOrEqual(0);
			expect(value).toBeLessThan(1);
		}
	});
});
