/**
 * @file Lightweight entity-component runtime — component registry and core
 * types.
 *
 * Pure `.ts`, no runes: the runtime is a cosmetic replay subsystem and never
 * touches game state. Unknown component names are tolerated no-ops, never
 * throws, so a mod-authored def degrades instead of wedging the queue.
 */

import type { CameraImpulse } from "$components/game/three/camera/cameraImpulse";

/** A 3-component position/direction tuple in the board's local, pre-yaw frame. */
export type Vec3 = [number, number, number];

/** Mutable per-entity runtime state, produced by component `create`/systems. */
export type EntityState = Record<string, unknown>;

/** One live entity instance. `components` is the declared (frozen) def params;
 *  `state` is the mutable bag systems read and patch. */
export interface Entity {
	instanceId: number;
	defId: string;
	handle?: string;
	components: Record<string, unknown>;
	state: Record<string, unknown>;
}

/**
 * @brief The sink a camera component hands its impulse to.
 *
 * The entity runtime only knows "something that accepts a camera impulse";
 * the concrete owner (the camera-impulse store) applies its own gates and
 * budget, so the entity layer stays a pure cosmetic subsystem.
 */
export interface CameraImpulseSink {
	/** Starts one impulse. The result is the impulse's id (or null when a
	 *  gate refused it) — the entity layer ignores it. */
	fire(impulse: CameraImpulse): number | null | void;
}

/** What a component's spawn hook may reach outside its own entity. */
export interface SpawnContext {
	/** The sink camera components fire into. Absent means the runtime has no
	 *  camera owner, and a camera component is then a silent no-op. */
	impulses?: CameraImpulseSink;
}

/**
 * A registered component kind. `create` seeds initial state on spawn;
 * `onSpawn` is the optional one-shot hook that runs when the entity spawns
 * (a camera component uses it to fire its single impulse).
 */
export type ComponentKind = {
	family: string;
	create(params: unknown, e: Entity): EntityState;
	onSpawn?(params: unknown, e: Entity, ctx: SpawnContext): void;
};

/** A pure system: read entity + dt + params, return a state patch. */
export type SystemFn = (entity: Entity, dt: number, params: unknown) => EntityState;

/**
 * engine-owned component → family table (22 components). One entity
 * may declare at most one component per family; the server enforces this
 * fail-closed, the client only uses it to classify systems.
 */
export const COMPONENT_FAMILIES: Record<string, string> = {
	"visual.model": "visual",
	"visual.shader": "visual",
	"visual.sprite": "visual",
	"visual.emoji": "visual",
	"movement.arc": "movement",
	"movement.linear": "movement",
	"movement.ballistic": "movement",
	"movement.static": "movement",
	"motion.oscillate": "motion",
	"motion.jitter": "motion",
	"motion.spin": "motion",
	"motion.spring": "motion",
	"motion.follow": "motion",
	"emitter.particles": "emitter",
	"audio.sound": "audio",
	"outcome.resolver": "outcome",
	"camera.shake": "camera",
	"camera.zoom": "camera",
	"camera.punch": "camera",
	"screen.effect": "screen",
	"lifetime.ttl": "lifetime",
	"lifetime.untilDespawn": "lifetime"
};

/**
 * @brief Maps component names to their kind + system. Unknown names resolve to
 * a tolerated no-op kind and a warning (never a throw).
 */
export class ComponentRegistry {
	static families: Record<string, string> = COMPONENT_FAMILIES;

	#kinds = new Map<string, ComponentKind>();
	#systems = new Map<string, SystemFn>();

	register(name: string, kind: ComponentKind): void {
		this.#kinds.set(name, kind);
	}

	registerSystem(name: string, fn: SystemFn): void {
		this.#systems.set(name, fn);
	}

	/** The kind for `name`, or a warned no-op for an unknown component. */
	get(name: string): ComponentKind {
		const kind = this.#kinds.get(name);
		if (kind) return kind;
		console.warn(`[entity] unknown component "${name}" — tolerated no-op`);
		return { family: "unknown", create: () => ({}) };
	}

	/** The system driving `name`, if one is registered. */
	getSystem(name: string): SystemFn | undefined {
		return this.#systems.get(name);
	}

	has(name: string): boolean {
		return this.#kinds.has(name);
	}
}
