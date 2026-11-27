import { gsap } from "gsap";
import { storeAnimation } from "$stores/animation.svelte";
import { noopEffectHandle, type EffectHandle } from "../effectHandle";
import { createDefaultFlightPose, type RenderContext } from "../renderContext";
import type { AnimationStep } from "../types";

export type HandJoltMode = "tremble" | "scatter";

const SEAT_PREFIX = "seat:";
const DEFAULT_DURATION_S = 0.45;
const MIN_DURATION_S = 0.05;
const MAX_DURATION_S = 3;
const DEFAULT_AMPLITUDE: Record<HandJoltMode, number> = { tremble: 0.08, scatter: 0.45 };
const MAX_AMPLITUDE = 2;
/** Hard cap so a huge hand cannot spawn hundreds of tweens. */
export const MAX_JOLTED_CARDS = 40;
/** Degrees of spin per world unit of amplitude. */
const SPIN_PER_AMPLITUDE = 60;
/** Lift per world unit of amplitude while a scattered card is out. */
const LIFT_PER_AMPLITUDE = 0.5;

function numberIn(value: unknown, fallback: number, min: number, max: number): number {
	return typeof value === "number" && Number.isFinite(value)
		? Math.min(Math.max(value, min), max)
		: fallback;
}

/** A stable -1..1 value per card index and channel. */
function signedNoise(index: number, salt: number): number {
	const value = Math.sin((index + 1) * 12.9898 + salt * 78.233) * 43758.5453;
	return (value - Math.floor(value)) * 2 - 1;
}

/**
 * Knocks every card of one seat's hand and settles it back. The target is
 * `seat:<username>`; the render context lists the cards (real ids for the POV
 * hand, `ring:<user>:<i>` for an opponent). Payload: `mode` tremble|scatter,
 * `amplitude` in world units, `duration` in seconds.
 *
 * `tremble` shakes each card in place with a decaying wobble; `scatter`
 * throws each card outward from the seat anchor with a lift and a spin, then
 * springs it back. Every card ends on its captured pose and is held against
 * its owner's idle sync until then. Blocking for `duration`; a no-op while
 * the queue fast-forwards or animations are off (reduced motion included).
 */
export function handJoltRenderer(step: AnimationStep, ctx: RenderContext): EffectHandle {
	if (ctx.fastForwarding === true || !storeAnimation.enabled) return noopEffectHandle();
	if (!step.target.startsWith(SEAT_PREFIX)) {
		console.warn(`handJolt step: target "${step.target}" is not a seat — skipped.`);
		return noopEffectHandle();
	}
	const username = step.target.slice(SEAT_PREFIX.length);
	const ids = (ctx.handCardIds?.(username) ?? []).slice(0, MAX_JOLTED_CARDS);
	if (ids.length === 0) return noopEffectHandle();

	let held = true;
	const release = (): void => {
		if (!held) return;
		held = false;
		for (const id of ids) ctx.holdPose?.(id, false);
	};

	try {
		for (const id of ids) ctx.holdPose?.(id, true);
		const timeline = gsap.timeline({ onComplete: release });

		const payload = step.payload ?? {};
		const mode: HandJoltMode = payload.mode === "scatter" ? "scatter" : "tremble";
		const amplitude = numberIn(payload.amplitude, DEFAULT_AMPLITUDE[mode], 0, MAX_AMPLITUDE);
		const duration = numberIn(payload.duration, DEFAULT_DURATION_S, MIN_DURATION_S, MAX_DURATION_S);
		let center: [number, number, number] = [0, 0, 0];
		if (mode === "scatter") {
			try {
				center = ctx.resolveAnchor(step.target);
			} catch {
				center = [0, 0, 0];
			}
		}

		ids.forEach((id, index) => {
			const pose = ctx.getPose(id, createDefaultFlightPose());
			const origin = { x: pose.x, y: pose.y, z: pose.z, spinDeg: pose.spinDeg };
			const bump = (): void => ctx.bumpPose?.(id);
			const spin = amplitude * SPIN_PER_AMPLITUDE * signedNoise(index, 3);
			if (mode === "tremble") {
				const kick = (salt: number): number => amplitude * signedNoise(index, salt);
				timeline.to(
					pose,
					{
						keyframes: {
							x: [origin.x + kick(1), origin.x - kick(1) * 0.7, origin.x + kick(1) * 0.4, origin.x],
							z: [origin.z + kick(2), origin.z - kick(2) * 0.6, origin.z + kick(2) * 0.3, origin.z],
							spinDeg: [
								origin.spinDeg + spin,
								origin.spinDeg - spin * 0.6,
								origin.spinDeg + spin * 0.3,
								origin.spinDeg
							]
						},
						duration,
						ease: "power1.out",
						onUpdate: bump
					},
					0
				);
				return;
			}
			const dx = origin.x - center[0];
			const dz = origin.z - center[2];
			const length = Math.hypot(dx, dz);
			const fallbackAngle = signedNoise(index, 5) * Math.PI;
			const dirX = length > 1e-4 ? dx / length : Math.cos(fallbackAngle);
			const dirZ = length > 1e-4 ? dz / length : Math.sin(fallbackAngle);
			const push = amplitude * (0.75 + 0.25 * signedNoise(index, 4));
			const out = duration * 0.3;
			timeline.to(
				pose,
				{
					x: origin.x + dirX * push,
					z: origin.z + dirZ * push,
					y: origin.y + amplitude * LIFT_PER_AMPLITUDE,
					spinDeg: origin.spinDeg + spin,
					duration: out,
					ease: "power3.out",
					onUpdate: bump
				},
				0
			);
			timeline.to(
				pose,
				{ ...origin, duration: duration - out, ease: "back.out(1.6)", onUpdate: bump },
				out
			);
		});
		return {
			blocking: timeline,
			persistent: false,
			skip(): void {
				timeline.progress(1, false);
				release();
			}
		};
	} catch (err) {
		release();
		throw err;
	}
}
