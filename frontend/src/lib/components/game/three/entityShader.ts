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
