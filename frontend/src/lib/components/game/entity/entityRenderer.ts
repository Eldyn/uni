/**
 * @file Entity renderer seam.
 *
 * The real renderer is `three/EntityLayer.svelte`: it observes
 * `EntityRuntime.live`, ticks the runtime once per frame, and mounts an
 * `EntityInstance` for every live entity. So the `mount/update/unmount`
 * callbacks below are not how an entity reaches the screen today — the
 * interface is reserved for a future non-Threlte renderer (and anything else
 * that wants spawn/despawn lifecycle hooks).
 *
 * `NoopEntityRenderer` is only the runtime's default when no renderer is
 * passed, which keeps the runtime headless and testable without pixels.
 */
import type { Entity } from "./registry";

export type { Entity };

/** Spawn/tick/despawn hooks a renderer may implement. Reserved: the Threlte
 *  layer draws from `EntityRuntime.live` instead of these callbacks. */
export interface EntityRenderer {
	mount(e: Entity): void;
	update(e: Entity, dt: number): void;
	unmount(id: number): void;
}

/** Draws nothing. The default so a runtime without a renderer still works
 *  (entity tests, replays) and never needs pixels. */
export class NoopEntityRenderer implements EntityRenderer {
	mount(_e: Entity): void {}
	update(_e: Entity, _dt: number): void {}
	unmount(_id: number): void {}
}

export const noopEntityRenderer = new NoopEntityRenderer();
