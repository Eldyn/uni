/**
 * @file particles.svelte.ts
 * @brief The single entry point animation steps use to spawn particle bursts.
 *
 * `emitParticles` only knows "spawn this emitter at this origin". A mounted
 * `ParticleField` registers itself here as the sink that owns the pool, so the
 * renderer never needs a scene reference. With no field mounted (unit tests,
 * a scene that has not booted yet) `spawn`/`clear` are deliberate no-ops.
 */

import type { ParticleEmitter } from "./particleEmitter";
import type { ParticleOrigin } from "./particlePool";
import { storeFxBudget } from "$stores/fxBudget.svelte";

/** The receiving end of a spawn: one mounted particle field. */
export interface ParticleSink {
	spawn(def: ParticleEmitter, origin: ParticleOrigin): void;
	clear(): void;
}

class StoreParticles {
	readonly #sinks = new Set<ParticleSink>();

	/** Number of fields currently receiving bursts (normally 0 or 1). */
	get sinkCount(): number {
		return this.#sinks.size;
	}

	/**
	 * @brief Registers a field as a burst sink.
	 *
	 * Registrations beyond `storeFxBudget.maxParticleSystems` are ignored and
	 * return a no-op disposer. Repeated registration of an already-registered
	 * sink is idempotent.
	 */
	register(sink: ParticleSink): () => void {
		if (!this.#sinks.has(sink) && this.#sinks.size >= storeFxBudget.maxParticleSystems) {
			return () => {};
		}
		this.#sinks.add(sink);
		return () => {
			this.#sinks.delete(sink);
		};
	}

	/** Fans one burst out to every registered field; a no-op without one. */
	spawn(def: ParticleEmitter, origin: ParticleOrigin): void {
		for (const sink of this.#sinks) sink.spawn(def, origin);
	}

	/** Clears every registered field; a no-op without one. */
	clear(): void {
		for (const sink of this.#sinks) sink.clear();
	}
}

export const storeParticles = new StoreParticles();
