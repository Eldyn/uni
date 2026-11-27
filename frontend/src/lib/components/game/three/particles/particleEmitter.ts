/**
 * @file particleEmitter.ts
 * @brief Shared particle-burst vocabulary and its defensive parser.
 *
 * One emitter shape serves both carriers: the `emitter.particles` entity
 * component and the `emitParticles` animation step's inline
 * `payload.particles` object. Content is mod-authored, so the parser accepts
 * `unknown`, never throws, and always returns a fully-defaulted, clamped
 * emitter — a malformed burst degrades to something drawable instead of
 * wedging the animation queue.
 */

/**
 * A particle burst. The parser fills every field; the look fields are
 * optional so a hand-built burst keeps the plain dot defaults.
 */
export interface ParticleEmitter {
	/** Particles per burst. */
	count: number;
	/** Burst lifetime in seconds; always > 0. */
	lifetime: number;
	/** Initial speed in world units per second; always >= 0. */
	speed: number;
	/** Emission cone spread in degrees; 0 = straight ahead, 360 = full sphere. */
	spreadDeg: number;
	/** Vertical acceleration in world units per second squared. */
	gravity: number;
	/** Particle quad size in world units; always > 0. */
	size: number;
	/** Tint as `#rrggbb`, lowercased. */
	color: string;
	/** Tint at the end of life as `#rrggbb`; equals `color` when omitted. */
	colorEnd?: string;
	/** Adds light instead of covering what is behind. */
	additive?: boolean;
	/** Velocity decay per second; 0 keeps the velocity. */
	drag?: number;
	/** Quad look: soft dot, glow halo, velocity streak or expanding ring. */
	shape?: ParticleShape;
	/** Fraction 0..1 of random speed loss per particle. */
	speedJitter?: number;
	/** Fraction 0..1 of random size loss per particle. */
	sizeJitter?: number;
	/** Size multiplier reached at the end of life; 1 keeps the size. */
	grow?: number;
}

export const PARTICLE_SHAPES = ["dot", "glow", "spark", "ring"] as const;
export type ParticleShape = (typeof PARTICLE_SHAPES)[number];

/**
 * The value every omitted or unusable field falls back to. `colorEnd` has no
 * default of its own: it follows `color`.
 */
export const PARTICLE_EMITTER_DEFAULTS: Readonly<Omit<Required<ParticleEmitter>, "colorEnd">> =
	Object.freeze({
		count: 24,
		lifetime: 0.6,
		speed: 4,
		spreadDeg: 90,
		gravity: -8,
		size: 0.08,
		color: "#ffcc00",
		additive: false,
		drag: 0,
		shape: "dot",
		speedJitter: 0,
		sizeJitter: 0,
		grow: 1
	});

/** Accepted ranges. Positively-bounded fields clamp to the minimum, not zero. */
export const PARTICLE_EMITTER_LIMITS = Object.freeze({
	countMin: 1,
	countMax: 256,
	lifetimeMin: 0.01,
	speedMin: 0,
	spreadDegMin: 0,
	spreadDegMax: 360,
	sizeMin: 0.001,
	dragMax: 20,
	jitterMax: 1,
	growMax: 20
});

const COLOR_PATTERN = /^#[0-9a-fA-F]{6}$/;

function isRecord(value: unknown): value is Record<string, unknown> {
	return typeof value === "object" && value !== null && !Array.isArray(value);
}

/** A finite number, or the fallback for anything else (NaN, Infinity, strings). */
function finiteOr(value: unknown, fallback: number): number {
	return typeof value === "number" && Number.isFinite(value) ? value : fallback;
}

function clamp(value: number, min: number, max: number): number {
	return Math.min(max, Math.max(min, value));
}

/**
 * @brief Parses one emitter definition into a fully-defaulted, clamped
 * `ParticleEmitter`.
 *
 * Returns `null` only when `raw` is not a plain object (null, primitives,
 * arrays), so a caller can tell "no burst configured" from "burst with
 * defaults". A present but malformed field keeps the default; out-of-range
 * numbers clamp; `color` must be exactly `#rrggbb` or it falls back.
 */
export function parseParticleEmitter(raw: unknown): Required<ParticleEmitter> | null {
	if (!isRecord(raw)) return null;

	const { countMin, countMax, lifetimeMin, speedMin, spreadDegMin, spreadDegMax, sizeMin } =
		PARTICLE_EMITTER_LIMITS;

	const count = Math.round(finiteOr(raw.count, PARTICLE_EMITTER_DEFAULTS.count));
	const lifetime = finiteOr(raw.lifetime, PARTICLE_EMITTER_DEFAULTS.lifetime);
	const speed = finiteOr(raw.speed, PARTICLE_EMITTER_DEFAULTS.speed);
	const spreadDeg = finiteOr(raw.spreadDeg, PARTICLE_EMITTER_DEFAULTS.spreadDeg);
	const gravity = finiteOr(raw.gravity, PARTICLE_EMITTER_DEFAULTS.gravity);
	const size = finiteOr(raw.size, PARTICLE_EMITTER_DEFAULTS.size);
	const color =
		typeof raw.color === "string" && COLOR_PATTERN.test(raw.color)
			? raw.color.toLowerCase()
			: PARTICLE_EMITTER_DEFAULTS.color;
	const colorEnd =
		typeof raw.colorEnd === "string" && COLOR_PATTERN.test(raw.colorEnd)
			? raw.colorEnd.toLowerCase()
			: color;
	const shape =
		PARTICLE_SHAPES.find((name) => name === raw.shape) ?? PARTICLE_EMITTER_DEFAULTS.shape;
	const { dragMax, jitterMax, growMax } = PARTICLE_EMITTER_LIMITS;

	return {
		count: clamp(count, countMin, countMax),
		lifetime: Math.max(lifetimeMin, lifetime),
		speed: Math.max(speedMin, speed),
		spreadDeg: clamp(spreadDeg, spreadDegMin, spreadDegMax),
		gravity,
		size: Math.max(sizeMin, size),
		color,
		colorEnd,
		additive: raw.additive === true,
		drag: clamp(finiteOr(raw.drag, PARTICLE_EMITTER_DEFAULTS.drag), 0, dragMax),
		shape,
		speedJitter: clamp(finiteOr(raw.speedJitter, 0), 0, jitterMax),
		sizeJitter: clamp(finiteOr(raw.sizeJitter, 0), 0, jitterMax),
		grow: clamp(finiteOr(raw.grow, PARTICLE_EMITTER_DEFAULTS.grow), 0, growMax)
	};
}
