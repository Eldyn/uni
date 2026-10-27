/**
 * @file particlePool.ts
 * @brief Pure fixed-capacity particle pool behind every `emitParticles` burst.
 *
 * Deliberately free of DOM/three imports: the pool owns the simulation state
 * (position, velocity, age, colour, size) and a GPU-driving component reads it
 * back, so the whole lifecycle is unit-testable without a GL context.
 *
 * Determinism matters more than variety here — replay and tests must produce
 * the same burst twice. Directions come from a stratified golden-angle spiral;
 * the only randomness is a caller-supplied seeded generator (or the pool's own
 * per-spawn seed). `Math.random` is never touched.
 */

import type { ParticleEmitter } from "./particleEmitter";

/** World-space spawn point: `[x, y, z]`. */
export type ParticleOrigin = readonly [number, number, number];

/** A seeded uniform generator returning values in `[0, 1)`. */
export type ParticleRandom = () => number;

/** One pooled particle. Dead slots keep their last values but are ignored. */
export interface Particle {
	x: number;
	y: number;
	z: number;
	vx: number;
	vy: number;
	vz: number;
	/** Seconds since spawn. */
	age: number;
	/** Total lifetime in seconds; always > 0 while active. */
	life: number;
	/** Quad size in world units. */
	size: number;
	/** Downward acceleration in world units / s², fixed at spawn. */
	gravity: number;
	/** Tint as linear 0..1 components. */
	r: number;
	g: number;
	b: number;
	/** Monotonic spawn order, used to find the oldest slot when full. */
	serial: number;
	active: boolean;
}

/** The golden angle (radians): the azimuth step that spreads samples evenly. */
export const GOLDEN_ANGLE_RADIANS = Math.PI * (3 - Math.sqrt(5));

const TAU = Math.PI * 2;
/** Floors a malformed lifetime so a slot can never divide by zero. */
const MIN_LIFETIME_SECONDS = 0.01;
const COLOR_PATTERN = /^#?([0-9a-f]{6})$/i;

/**
 * @brief mulberry32 — a tiny deterministic PRNG.
 *
 * Same seed and call sequence always yield the same values, which is what
 * makes a burst reproducible across a replay (and assertable in a test).
 */
export function createSeededRandom(seed: number): ParticleRandom {
	let state = Number.isFinite(seed) ? seed >>> 0 : 0;
	return () => {
		state = (state + 0x6d2b79f5) >>> 0;
		let value = state;
		value = Math.imul(value ^ (value >>> 15), value | 1);
		value ^= value + Math.imul(value ^ (value >>> 7), value | 61);
		return ((value ^ (value >>> 14)) >>> 0) / 4294967296;
	};
}

/** Converts an authored `#rrggbb` tint to linear 0..1 components. */
export function colorToRgb(color: string): readonly [number, number, number] {
	const match = COLOR_PATTERN.exec(color);
	if (!match) return [1, 1, 1];
	const value = Number.parseInt(match[1], 16);
	return [((value >> 16) & 0xff) / 255, ((value >> 8) & 0xff) / 255, (value & 0xff) / 255];
}

function createSlot(): Particle {
	return {
		x: 0,
		y: 0,
		z: 0,
		vx: 0,
		vy: 0,
		vz: 0,
		age: 0,
		life: 0,
		size: 0,
		gravity: 0,
		r: 1,
		g: 1,
		b: 1,
		serial: 0,
		active: false
	};
}

function finiteOr(value: number, fallback: number): number {
	return Number.isFinite(value) ? value : fallback;
}

/**
 * @brief A preallocated pool of particle slots with a hard capacity.
 *
 * The capacity is the runtime `maxParticles` budget. Spawning more than the
 * pool can hold is never an error: the oldest live particles (lowest serial)
 * are retired to make room, so a flood of bursts degrades to the newest
 * particles instead of clipping new bursts or throwing (spec 5).
 */
export class ParticlePool {
	readonly #slots: Particle[];
	#live = 0;
	#cursor = 0;
	#serial = 0;
	#spawnCount = 0;

	constructor(maxParticles: number) {
		const capacity = Math.max(0, Math.floor(finiteOr(maxParticles, 0)));
		this.#slots = Array.from({ length: capacity }, createSlot);
	}

	get capacity(): number {
		return this.#slots.length;
	}

	get liveCount(): number {
		return this.#live;
	}

	/** Read-only view of every slot, live or dead, for the GPU writer. */
	get slots(): readonly Particle[] {
		return this.#slots;
	}

	/**
	 * @brief Allocates up to `def.count` particles at `origin`.
	 *
	 * Directions are stratified over the emitter's cone with a golden-angle
	 * azimuth plus one seeded jitter per particle. When the pool is full, the
	 * oldest live particles are dropped first; a single burst larger than the
	 * whole capacity is clipped to `capacity` particles.
	 *
	 * Returns the number of particles actually spawned.
	 */
	spawn(
		def: ParticleEmitter,
		origin: ParticleOrigin,
		rng: ParticleRandom = this.#nextRandom()
	): number {
		const capacity = this.#slots.length;
		if (capacity === 0) return 0;

		const requested = Math.min(capacity, Math.max(0, Math.floor(finiteOr(def.count, 0))));
		if (requested === 0) return 0;

		const overflow = this.#live + requested - capacity;
		if (overflow > 0) this.#evictOldest(overflow);

		const speed = Math.max(0, finiteOr(def.speed, 0));
		const lifetime = Math.max(MIN_LIFETIME_SECONDS, finiteOr(def.lifetime, MIN_LIFETIME_SECONDS));
		const spreadDeg = Math.min(360, Math.max(0, finiteOr(def.spreadDeg, 0)));
		// `spreadDeg` is the full cone angle; half of it is the maximum polar
		// angle from "straight ahead" (+Y). 360° therefore reaches a sphere.
		const maxPolar = (spreadDeg / 360) * Math.PI;
		const size = Math.max(0, finiteOr(def.size, 0));
		const gravity = finiteOr(def.gravity, 0);
		const [red, green, blue] = colorToRgb(def.color);
		const originX = finiteOr(origin[0], 0);
		const originY = finiteOr(origin[1], 0);
		const originZ = finiteOr(origin[2], 0);

		const freeSlots: Particle[] = [];
		let scanned = 0;
		while (freeSlots.length < requested && scanned < capacity) {
			const slot = this.#slots[(this.#cursor + scanned) % capacity];
			if (!slot.active) freeSlots.push(slot);
			scanned++;
		}
		this.#cursor = (this.#cursor + scanned) % capacity;

		let spawned = 0;
		for (const slot of freeSlots) {
			const t = (spawned + 0.5) / requested;
			const polar = maxPolar * t;
			const jitter = finiteOr(rng(), 0);
			const azimuth = spawned * GOLDEN_ANGLE_RADIANS + Math.min(1, Math.max(0, jitter)) * TAU;
			const sinPolar = Math.sin(polar);

			slot.x = originX;
			slot.y = originY;
			slot.z = originZ;
			slot.vx = Math.cos(azimuth) * sinPolar * speed;
			slot.vy = Math.cos(polar) * speed;
			slot.vz = Math.sin(azimuth) * sinPolar * speed;
			slot.age = 0;
			slot.life = lifetime;
			slot.size = size;
			slot.gravity = gravity;
			slot.r = red;
			slot.g = green;
			slot.b = blue;
			slot.serial = this.#serial++;
			slot.active = true;
			this.#live++;
			spawned++;
		}

		return spawned;
	}

	/**
	 * @brief Advances every live particle by `dt` seconds.
	 *
	 * Semi-implicit Euler: gravity updates velocity first, then velocity moves
	 * the position. A particle whose age reaches its lifetime retires this
	 * frame instead of moving a last time.
	 */
	tick(dt: number): void {
		if (!Number.isFinite(dt) || dt <= 0 || this.#live === 0) return;

		for (const particle of this.#slots) {
			if (!particle.active) continue;

			particle.age += dt;
			if (particle.age >= particle.life) {
				particle.active = false;
				this.#live--;
				continue;
			}

			particle.vy += particle.gravity * dt;
			particle.x += particle.vx * dt;
			particle.y += particle.vy * dt;
			particle.z += particle.vz * dt;
		}
	}

	/** Retires every particle immediately. Spawn serials keep increasing. */
	clear(): void {
		for (const particle of this.#slots) {
			if (particle.active) particle.active = false;
		}
		this.#live = 0;
		this.#cursor = 0;
	}

	#nextRandom(): ParticleRandom {
		this.#spawnCount++;
		return createSeededRandom(this.#spawnCount * 0x9e3779b1);
	}

	#evictOldest(count: number): void {
		if (count <= 0) return;
		const live = this.#slots.filter((slot) => slot.active);
		live.sort((left, right) => left.serial - right.serial);
		const evicted = Math.min(count, live.length);
		for (let index = 0; index < evicted; index++) {
			live[index].active = false;
			this.#live--;
		}
	}
}
