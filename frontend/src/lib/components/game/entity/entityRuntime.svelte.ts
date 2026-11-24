/**
 * @file EntityRuntime — the client-side entity-component runtime.
 *
 * A cosmetic replay subsystem: it drives entity systems and a renderer but
 * never reads or writes game state. The client is tolerant — an unknown def,
 * unknown component, missing anchor, over-cap spawn or duplicate handle all
 * degrade with a warning and never throw.
 */
import { SvelteMap } from "svelte/reactivity";
import {
	COMPONENT_FAMILIES,
	ComponentRegistry,
	type CameraImpulseSink,
	type ComponentKind,
	type Entity,
	type SpawnContext,
	type Vec3
} from "./registry";
import { registerCameraComponents } from "./cameraComponents";
import { moveSystems } from "./systems/move";
import { motionSystems } from "./systems/motion";
import { lifetimeSystems } from "./systems/lifetime";
import { noopEntityRenderer, type EntityRenderer } from "./entityRenderer";
import type { AnimationPayload, AnimationRequest } from "./animationRequest";
import { DEFAULT_FX_BUDGET } from "$stores/fxBudget.svelte";

const MOVE_ORDER = ["movement.static", "movement.linear", "movement.arc", "movement.ballistic"];
const MOTION_ORDER = [
	"motion.oscillate",
	"motion.jitter",
	"motion.spin",
	"motion.spring",
	"motion.follow"
];
const LIFETIME_ORDER = ["lifetime.untilDespawn", "lifetime.ttl"];

export interface EntityDef {
	components: Record<string, unknown>;
}

export interface EntityRuntimeOptions {
	maxEntities?: number;
	/** Reserved lifecycle hooks (see `entityRenderer.ts`). The Threlte
	 *  `EntityLayer` renders from `live` instead; absent means the no-op
	 *  renderer, so the runtime stays headless. */
	renderer?: EntityRenderer;
	registry?: ComponentRegistry;
	/** Where the `camera.*` components fire their impulse. Absent means the
	 *  runtime has no camera owner, and a camera component stays silent. */
	impulses?: CameraImpulseSink;
}

/** A registry seeded with all component kinds plus the three system sets. */
function defaultRegistry(): ComponentRegistry {
	const registry = new ComponentRegistry();
	for (const [name, family] of Object.entries(COMPONENT_FAMILIES)) {
		registry.register(name, { family, create: () => ({}) });
	}
	registerCameraComponents(registry);
	for (const set of [moveSystems, motionSystems, lifetimeSystems]) {
		for (const [name, system] of Object.entries(set)) {
			registry.registerSystem(name, system);
		}
	}
	return registry;
}

/**
 * All positions in an `Entity`'s state — `position`, `offset` and every value
 * in `state.anchors` — are **board-local and pre-yaw**. They use the same
 * unrotated frame as the playmat, the seats and the table-bound card anchors,
 * because `EntityLayer` is mounted inside `Scene3D`'s rotating board group:
 * the spectator yaw is applied by that parent group and must never be folded
 * into these values. Any future card/seat anchor resolution has to resolve
 * into this same unrotated frame.
 */
export class EntityRuntime {
	#nextId = 1;
	#animationToken = 0;
	/** Reactive map the Threlte entity layer observes: spawn/despawn drive what
	 *  it mounts (mirrors cardRegistry's SvelteSet idiom). The optional
	 *  `EntityRenderer` callbacks stay reserved for a non-Threlte renderer. */
	#entities = new SvelteMap<number, Entity>();
	#handles = new Map<string, number>();
	/** Shared anchor map: anchor address -> entity instanceId, written by
	 *  `attachTo` and read when resolving movement `$origin`/`$target` refs. */
	#anchors = new Map<string, number>();
	#defs = new Map<string, EntityDef>();
	/** `${instanceId}|${anchor}` refs already warned about, so a missing anchor
	 *  warns once instead of every tick. */
	#warnedAnchors = new Set<string>();
	#maxEntities: number;
	#renderer: EntityRenderer;
	#registry: ComponentRegistry;
	#impulses?: CameraImpulseSink;

	constructor(options: EntityRuntimeOptions = {}) {
		this.#maxEntities = options.maxEntities ?? DEFAULT_FX_BUDGET.maxEntities;
		this.#renderer = options.renderer ?? noopEntityRenderer;
		this.#registry = options.registry ?? defaultRegistry();
		this.#impulses = options.impulses;
	}

	/** Seed a def (the server `defs` packet feeds these). */
	define(defId: string, def: EntityDef): void {
		this.#defs.set(defId, def);
	}

	/** The live entity for an instance id, or `undefined`. Read-only accessor for
	 *  step renderers that need the spawned entity's def components — e.g. the
	 *  `outcome.resolver` selection in `spawnEntity` (T9). */
	get(instanceId: number): Entity | undefined {
		return this.#entities.get(instanceId);
	}

	/**
	 * Spawns an entity from a seeded def. `as` names the handle the entity is
	 * addressed by; `quiet` suppresses the one-shot spawn effects (a camera
	 * impulse) while the entity itself still comes up — that is how a
	 * fast-forwarded spawn stays silent.
	 */
	spawn(defId: string, opts: { as?: string; quiet?: boolean } = {}): number {
		const def = this.#defs.get(defId);
		if (!def) {
			console.warn(`[entity] spawn of unknown def "${defId}" — dropped`);
			return 0;
		}
		if (this.#entities.size >= this.#maxEntities) {
			console.warn(
				`[entity] spawn dropped: entity cap (${this.#maxEntities}) reached — "${defId}" not spawned`
			);
			return 0;
		}

		const instanceId = this.#nextId++;
		const entity: Entity = {
			instanceId,
			defId,
			components: { ...def.components },
			state: {
				position: [0, 0, 0],
				offset: [0, 0, 0],
				velocity: [0, 0, 0],
				angle: 0,
				age: 0,
				expired: false,
				anchors: {}
			}
		};

		const handle = opts.as ? this.#uniqueHandle(opts.as) : String(instanceId);
		entity.handle = handle;
		this.#handles.set(handle, instanceId);

		const kinds = new Map<string, ComponentKind>();
		for (const [name, params] of Object.entries(entity.components)) {
			const kind = this.#registry.get(name);
			kinds.set(name, kind);
			Object.assign(entity.state, kind.create(params, entity));
		}

		this.#entities.set(instanceId, entity);
		this.#renderer.mount(entity);

		if (!opts.quiet) {
			const ctx: SpawnContext = { impulses: this.#impulses };
			for (const [name, params] of Object.entries(entity.components)) {
				kinds.get(name)?.onSpawn?.(params, entity, ctx);
			}
		}
		return instanceId;
	}

	despawn(id: number): void {
		const entity = this.#entities.get(id);
		if (!entity) return;
		this.#entities.delete(id);
		if (entity.handle !== undefined) this.#handles.delete(entity.handle);
		for (const [anchor, anchoredId] of this.#anchors) {
			if (anchoredId === id) this.#anchors.delete(anchor);
		}
		for (const key of this.#warnedAnchors) {
			if (key.startsWith(`${id}|`)) this.#warnedAnchors.delete(key);
		}
		this.#renderer.unmount(id);
	}

	setState(id: number, patch: Record<string, unknown>): void {
		const entity = this.#entities.get(id);
		if (!entity) {
			console.warn(`[entity] setState on unknown entity ${id} — ignored`);
			return;
		}
		Object.assign(entity.state, patch);
	}

	/** Start a clip on a live entity. The token lets the renderer tell a repeat
	 *  request from a no-op. An unknown id or a same-clip non-restart is
	 *  ignored. */
	animate(instanceId: number, payload: AnimationPayload): boolean {
		const entity = this.#entities.get(instanceId);
		if (entity === undefined) return false;
		const current = entity.state.animation as { name?: unknown } | undefined;
		if (!payload.restart && current?.name === payload.clip) return false;
		const request: AnimationRequest = {
			name: payload.clip,
			loop: payload.loop,
			speed: payload.speed,
			fade: payload.fade,
			token: ++this.#animationToken
		};
		entity.state.animation = request;
		return true;
	}

	/** Register the entity under an anchor address so movement `$origin` /
	 *  `$target` (and `motion.*.target`) refs resolve to its position. */
	attachTo(id: number, anchor: string): void {
		if (!this.#entities.has(id)) {
			console.warn(`[entity] attachTo unknown entity ${id} — ignored`);
			return;
		}
		this.#anchors.set(anchor, id);
	}

	resolve(address: string): Entity | undefined {
		if (address.startsWith("entity:")) {
			const id = this.#handles.get(address.slice("entity:".length));
			return id === undefined ? undefined : this.#entities.get(id);
		}
		const anchoredId = this.#anchors.get(address);
		return anchoredId === undefined ? undefined : this.#entities.get(anchoredId);
	}

	tick(deltaS: number): void {
		for (const entity of this.#entities.values()) {
			this.#resolveAnchors(entity);
			this.#applySystems(entity, deltaS, MOVE_ORDER);
			this.#applySystems(entity, deltaS, MOTION_ORDER);
			this.#applySystems(entity, deltaS, LIFETIME_ORDER);
			this.#renderer.update(entity, deltaS);
		}
		const expired: number[] = [];
		for (const entity of this.#entities.values()) {
			if (entity.state.expired === true) expired.push(entity.instanceId);
		}
		for (const id of expired) this.despawn(id);
	}

	get liveCount(): number {
		return this.#entities.size;
	}

	/** Read-only reactive view for the render layer (SvelteMap iteration tracks
	 *  spawn/despawn; state changes are read per tick, not through this map). */
	get live(): ReadonlyMap<number, Entity> {
		return this.#entities;
	}

	#uniqueHandle(requested: string): string {
		if (!this.#handles.has(requested)) return requested;
		let suffix = 2;
		while (this.#handles.has(`${requested}#${suffix}`)) suffix++;
		const handle = `${requested}#${suffix}`;
		console.warn(`[entity] handle "${requested}" in use — auto-suffixed to "${handle}"`);
		return handle;
	}

	#applySystems(entity: Entity, dt: number, order: string[]): void {
		for (const name of order) {
			const params = entity.components[name];
			if (params === undefined) continue;
			const system = this.#registry.getSystem(name);
			if (!system) continue;
			Object.assign(entity.state, system(entity, dt, params));
		}
	}

	/** Resolve every anchor address this entity references into concrete
	 *  board-local, pre-yaw positions (see the class doc), stashing them on
	 *  `state.anchors` for the pure systems. */
	#resolveAnchors(entity: Entity): void {
		const refs = new Set<string>();
		for (const name of ["movement.arc", "movement.linear", "movement.ballistic"]) {
			const params = entity.components[name] as { from?: string; to?: string } | undefined;
			if (params?.from) refs.add(params.from);
			if (params?.to) refs.add(params.to);
		}
		for (const name of ["motion.spring", "motion.follow"]) {
			const params = entity.components[name] as { target?: string } | undefined;
			if (params?.target) refs.add(params.target);
		}
		const anchors: Record<string, Vec3> = {};
		for (const ref of refs) {
			const position = this.#anchorPosition(ref);
			if (position) {
				anchors[ref] = position;
				continue;
			}
			const key = `${entity.instanceId}|${ref}`;
			if (this.#warnedAnchors.has(key)) continue;
			this.#warnedAnchors.add(key);
			console.warn(`[entity] anchor "${ref}" for entity ${entity.instanceId} not found — degraded`);
		}
		entity.state.anchors = anchors;
	}

	#anchorPosition(address: string): Vec3 | undefined {
		if (address.startsWith("entity:")) {
			const entity = this.resolve(address);
			return entity ? (entity.state.position as Vec3) : undefined;
		}
		const anchoredId = this.#anchors.get(address);
		if (anchoredId === undefined) return undefined;
		const entity = this.#entities.get(anchoredId);
		return entity ? (entity.state.position as Vec3) : undefined;
	}
}
