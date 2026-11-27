import { gsap } from "gsap";
import { storeDamageFx } from "$stores/damageFx.svelte";
import type { RenderContext } from "../renderContext";
import type { AnimationStep } from "../types";

const DEFAULT_INTENSITY = 0.7;
const DEFAULT_DURATION_S = 0.5;
const MAX_DURATION_S = 2;
const MAX_PUNCH = 0.45;

function numberIn(value: unknown, fallback: number, min: number, max: number): number {
	return typeof value === "number" && Number.isFinite(value)
		? Math.min(Math.max(value, min), max)
		: fallback;
}

/**
 * A full-screen tinted flash on the shared damage overlay, plus an optional
 * camera punch. Payload: `color` `#rrggbb` (red by default), `intensity`
 * 0..1, `duration` seconds of fade, `punch` 0..0.45. It never blocks the beat
 * and is silent while the queue fast-forwards or animations are off.
 */
export function screenFlashRenderer(step: AnimationStep, ctx: RenderContext): gsap.core.Timeline {
	if (ctx.fastForwarding === true) return gsap.timeline();
	const payload = step.payload ?? {};
	storeDamageFx.flash({
		color: typeof payload.color === "string" ? payload.color : undefined,
		intensity: numberIn(payload.intensity, DEFAULT_INTENSITY, 0, 1),
		duration: numberIn(payload.duration, DEFAULT_DURATION_S, 0.05, MAX_DURATION_S),
		punch: numberIn(payload.punch, 0, 0, MAX_PUNCH)
	});
	return gsap.timeline();
}
