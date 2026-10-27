import { gsap } from "gsap";
import type { AnimationStep } from "../types";
import type { RenderContext } from "../renderContext";
import { noopEffectHandle, type EffectHandle } from "../effectHandle";
import {
	parseParticleEmitter,
	type ParticleEmitter
} from "$components/game/three/particles/particleEmitter";
import type { ParticleOrigin } from "$components/game/three/particles/particlePool";
import { storeParticles } from "$components/game/three/particles/particles.svelte";
import { storeRenderSettings } from "$stores/renderSettings.svelte";

/** Where a burst lands when the step has no resolvable target: the middle of
 *  the table, just above the felt so it reads as bursting out of the mat
 *  rather than lying on its surface. World space — anchors arriving from
 *  `ctx.resolveAnchor` are already folded through the board's yaw. */
export const PARTICLE_FALLBACK_ORIGIN: ParticleOrigin = [0, 0.2, 0];

/** Targets that name no single world point, so they take the fallback. */
const ANCHORLESS_TARGETS = new Set(["screen", "table"]);

function isFiniteTriple(value: unknown): value is [number, number, number] {
	return (
		Array.isArray(value) &&
		value.length === 3 &&
		value.every((component) => typeof component === "number" && Number.isFinite(component))
	);
}

/** Resolves the step target to a world-space burst origin. A target with no
 *  anchor is a content bug, not a wedged queue: warn once and burst at the
 *  board center instead of throwing into the beat. */
function resolveBurstOrigin(step: AnimationStep, ctx: RenderContext): ParticleOrigin {
	if (ANCHORLESS_TARGETS.has(step.target)) return PARTICLE_FALLBACK_ORIGIN;

	try {
		const anchor = ctx.resolveAnchor(step.target);
		if (isFiniteTriple(anchor)) return [anchor[0], anchor[1], anchor[2]];
	} catch {
		// Fall through to the centre burst: an unresolvable anchor must never
		// break the beat.
	}

	console.warn(
		`emitParticles step: no world anchor for target "${step.target}" — bursting at the board center.`
	);
	return PARTICLE_FALLBACK_ORIGIN;
}

/** Reads the burst definition off the step. Only the inline `payload.particles`
 *  object is live: the reserved `payload.emitter` id names a registry entry
 *  that does not exist yet, so it warns once and plays nothing. */
function parseStepEmitter(step: AnimationStep): ParticleEmitter | null {
	const emitter = parseParticleEmitter(step.payload?.particles);
	if (emitter) return emitter;

	const named = step.payload?.emitter;
	if (typeof named === "string" && named.length > 0) {
		console.warn(
			`emitParticles step: named emitter "${named}" has no registry yet — skipped. Give the step inline payload.particles to spawn a burst.`
		);
		return null;
	}

	console.warn(
		`emitParticles step for target "${step.target}" is missing an inline payload.particles object — skipped.`
	);
	return null;
}

/**
 * Spawns one mod-authored burst at the step's target and blocks the beat for
 * the emitter's lifetime, so the burst finishes with the beat that asked for
 * it.
 *
 * The spawn lives on the timeline rather than at renderer-call time: the
 * registry calls the renderer when the beat starts but places the blocking
 * timeline at the step's `atS` (or its group's shared offset), so spawning
 * eagerly would fire the burst early and then leave the queue waiting on an
 * already-finished effect. `skip()` clears only a burst that actually spawned;
 * a skip before the offset must not wipe unrelated particles.
 *
 * A burst nobody will render — particles switched off by a gate, or no field
 * mounted to receive it — is a no-op with no blocking timeline, so the beat
 * never waits out a lifetime of nothing.
 */
export function emitParticlesRenderer(step: AnimationStep, ctx: RenderContext): EffectHandle {
	const emitter = parseStepEmitter(step);
	if (!emitter) return noopEffectHandle();
	if (!storeRenderSettings.particlesActive || storeParticles.sinkCount === 0)
		return noopEffectHandle();
	if (ctx.fastForwarding) return noopEffectHandle();

	const origin = resolveBurstOrigin(step, ctx);
	const timeline = gsap.timeline();
	let spawned = false;
	timeline.call(
		() => {
			spawned = true;
			storeParticles.spawn(emitter, origin);
		},
		[],
		0
	);
	timeline.to({}, { duration: emitter.lifetime }, 0);

	return {
		blocking: timeline,
		persistent: false,
		skip(): void {
			if (spawned) {
				spawned = false;
				storeParticles.clear();
			}
			timeline.kill();
		}
	};
}
