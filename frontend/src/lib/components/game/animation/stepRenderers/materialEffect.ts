import { gsap } from "gsap";
import type { AnimationStep } from "../types";
import type { RenderContext } from "../renderContext";
import { parseMaterialEffectPayload, storeMaterialEffect } from "$stores/materialEffect.svelte";

/** A measurable timeline already at its end, so the beat never waits. */
function completedNoopTimeline(): gsap.core.Timeline {
	const timeline = gsap.timeline();
	timeline.to({}, { duration: 0.001 });
	timeline.time(timeline.duration());
	return timeline;
}

/** One warning per target keeps a looping bad step from flooding the console. */
const warned = new Set<string>();

function warnOnce(cardId: string, message: string): void {
	const key = `materialEffect:${cardId}`;
	if (warned.has(key)) return;
	warned.add(key);
	console.warn(message);
}

/** Animates a card's shader parameters for one beat.
 *
 *  The card must already have a compiled mod shader registered in the store;
 *  a missing payload, an unknown card or a fast-forward resolves as an
 *  already-complete no-op so a bad step never stalls the queue. */
export function materialEffectRenderer(
	step: AnimationStep,
	ctx: RenderContext
): gsap.core.Timeline {
	const payload = parseMaterialEffectPayload(step.payload);
	const cardId = step.target.replace(/^card:/, "");
	if (payload === null) {
		warnOnce(cardId, `materialEffect step on target "${step.target}" has no params — skipped.`);
		return completedNoopTimeline();
	}
	if (!storeMaterialEffect.has(cardId)) {
		warnOnce(
			cardId,
			`materialEffect step on target "${step.target}" has no live shader — skipped.`
		);
		return completedNoopTimeline();
	}
	if (ctx.fastForwarding) return completedNoopTimeline();
	return storeMaterialEffect.animate(cardId, payload);
}
