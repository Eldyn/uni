/**
 * @file cameraComponents.ts
 * @brief The `camera.*` entity components — one transient camera impulse each.
 *
 * `camera.shake`, `camera.zoom` and `camera.punch` carry the mod-authored
 * parameters of one impulse; the component fires it once, when the entity
 * spawns. The impulse itself is parsed by `parseCameraImpulse` (which defaults
 * and clamps every field) and handed to the runtime's sink, so the camera
 * owner stays the only place that decides whether the camera may move.
 *
 * A missing sink is a silent no-op, and unusable params warn once and fire
 * nothing: a mod with a broken camera component degrades instead of wedging
 * the match.
 */
import { parseCameraImpulse } from "$components/game/three/camera/cameraImpulse";
import type { ComponentKind, ComponentRegistry, Entity, SpawnContext } from "./registry";

/** The camera component names, in the order they are registered. */
export const CAMERA_COMPONENT_NAMES = ["camera.shake", "camera.zoom", "camera.punch"] as const;

/** Builds the kind of one camera component: the impulse fires on spawn. */
function cameraKind(name: string): ComponentKind {
	return {
		family: "camera",
		create: () => ({}),
		onSpawn(params: unknown, entity: Entity, ctx: SpawnContext): void {
			// Without a sink there is no camera owner: nothing to fire into, so
			// there is nothing to warn about either.
			if (!ctx.impulses) return;
			const impulse = parseCameraImpulse(name, params);
			if (!impulse) {
				console.warn(
					`[entity] camera component "${name}" on entity ${entity.instanceId} has unusable params — no impulse fired`
				);
				return;
			}
			ctx.impulses.fire(impulse);
		}
	};
}

/**
 * @brief Registers the three camera kinds on `registry`, replacing the
 * generic family-only kinds the runtime seeds every component with.
 */
export function registerCameraComponents(registry: ComponentRegistry): void {
	for (const name of CAMERA_COMPONENT_NAMES) {
		registry.register(name, cameraKind(name));
	}
}
