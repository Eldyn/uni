/**
 * @file entityShader.ts
 * @brief Pure mapping from an entity's live state to the engine uniform frame.
 *
 * The shader component owns the clock; this module only reads the entity and
 * returns the values the uniform ABI expects. Missing components and state
 * fall back to the documented zero defaults instead of throwing.
 */

import type { UniformFrame } from "$components/game/fx/uniformAbi";
import type { Entity, Vec3 } from "../entity/registry";
import { readAnchor, readNumber, readVec3 } from "../entity/systems/util";

export interface EntityShaderClock {
	/** Scene seconds since the material mounted. */
	time: number;
	/** Seconds since the material mounted. */
	age: number;
	/** Frame delta seconds. */
	delta: number;
}

/** Upper bound on one integration step, so a stalled tab cannot jump. */
const MAX_TRAVEL_DELTA_SECONDS = 0.1;

/**
 * @brief Adds `velocity * delta` to `travel` in place and returns it.
 *
 * The sum feeds `uTravel`, so a shader can roll its face by distance moved
 * and keep the phase when the entity stops.
 */
export function integrateTravel(travel: Vec3, velocity: Vec3, delta: number): Vec3 {
	const step = Number.isFinite(delta) ? Math.min(Math.max(delta, 0), MAX_TRAVEL_DELTA_SECONDS) : 0;
	for (let axis = 0; axis < 3; axis++) {
		const v = velocity[axis];
		if (Number.isFinite(v)) travel[axis] += v * step;
	}
	return travel;
}

export function entityShaderFrame(entity: Entity, clock: EntityShaderClock): UniformFrame {
	const state = entity.state;
	const ttl = entity.components["lifetime.ttl"] as { seconds?: unknown } | undefined;
	const lifetime = readNumber(ttl?.seconds, 0);
	const age = readNumber(state.age, 0);
	const progress = lifetime > 0 ? Math.min(Math.max(age / lifetime, 0), 1) : 0;

	const velocity = readVec3(state.velocity, [0, 0, 0]);
	let origin: Vec3 = [0, 0, 0];
	let target: Vec3 = [0, 0, 0];
	for (const [name, params] of Object.entries(entity.components)) {
		if (!name.startsWith("movement.")) continue;
		const movement = params as { from?: unknown; to?: unknown };
		origin = readAnchor(entity, movement.from) ?? origin;
		target = readAnchor(entity, movement.to) ?? target;
		break;
	}

	const outcome = state.outcome as { value?: unknown; index?: unknown } | undefined;
	return {
		uTime: clock.time,
		uDelta: clock.delta,
		uAge: clock.age,
		uLifetime: lifetime,
		uProgress: progress,
		uVelocity: velocity,
		uSpeed: Math.hypot(velocity[0], velocity[1], velocity[2]),
		uOutcomeValue: readNumber(outcome?.value, 0),
		uOutcomeIndex: readNumber(outcome?.index, 0),
		uActiveColor: [1, 1, 1],
		uTargetPosition: target,
		uOriginPosition: origin
	};
}
