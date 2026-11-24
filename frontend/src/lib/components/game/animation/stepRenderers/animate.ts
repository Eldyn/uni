import { parseAnimationPayload } from "$components/game/entity/animationRequest";
import { noopEffectHandle, type EffectHandle } from "../effectHandle";
import type { RenderContext } from "../renderContext";
import type { AnimationStep } from "../types";

/** Switches a model or sprite clip on a live entity. Non-blocking: a visual
 *  clip must never hold the beat queue. */
export function animateRenderer(step: AnimationStep, ctx: RenderContext): EffectHandle {
	const runtime = ctx.entityRuntime;
	const entity = runtime?.resolve(step.target);
	if (!runtime || !entity) {
		console.warn(`animate step: target "${step.target}" did not resolve to an entity — skipped.`);
		return noopEffectHandle();
	}
	const payload = parseAnimationPayload(step.payload);
	if (payload === null) {
		console.warn(`animate step: no valid payload.clip for target "${step.target}" — skipped.`);
		return noopEffectHandle();
	}
	runtime.animate(entity.instanceId, payload);
	return noopEffectHandle();
}
