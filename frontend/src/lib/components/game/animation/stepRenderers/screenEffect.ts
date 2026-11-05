import { gsap } from "gsap";
import type { AnimationStep } from "../types";
import type { RenderContext } from "../renderContext";
import type { EffectHandle, StepResult } from "../effectHandle";
import {
	parseScreenEffect,
	warnUnknownScreenEffect
} from "$components/game/three/post/screenEffect";
import { storeScreenEffect } from "$stores/screenEffect.svelte";

/** The no-op shape the reserved stub used: a measurable timeline already
 *  sitting at its end, so progress() reads 1 and the beat never waits on it. */
function completedNoopTimeline(): gsap.core.Timeline {
	const timeline = gsap.timeline();
	// Add a dummy instant animation to give the timeline a measurable duration,
	// then complete it so progress() returns 1
	timeline.to({}, { duration: 0.001 });
	timeline.time(timeline.duration());
	return timeline;
}

/** A mod-authored full-screen post effect for one beat.
 *
 *  The parsed effect fires on the controller immediately and the blocking
 *  timeline holds the beat for the effect's own duration, so the beat ends
 *  with the effect. A step skipped early cancels the impulse it fired — the
 *  skip-cancel idiom from the other beat renderers — so a fast-forward never
 *  leaves the effect burning over the next beat; an effect that ran to its
 *  end expired inside the controller and is never cancelled.
 *
 *  An unknown effect (warned once by the parser module) or a closed gate
 *  resolves as an already-complete no-op, so a bad step never stalls the
 *  queue. */
export function screenEffectRenderer(step: AnimationStep, ctx: RenderContext): StepResult {
	const effect = parseScreenEffect(step.payload);
	if (!effect) {
		warnUnknownScreenEffect(step.payload);
		return completedNoopTimeline();
	}
	// A fast-forwarded step is decoration: firing and immediately cancelling it
	// wastes a tween, so mirror the sibling renderers' early out.
	if (ctx.fastForwarding) return completedNoopTimeline();

	const id = storeScreenEffect.fire(effect, "beat");
	if (id === null) return completedNoopTimeline();

	const timeline = gsap.timeline();
	timeline.to({}, { duration: effect.duration });

	// Natural completion flips the flag before any late skip() can: the
	// controller already expired the entry itself, so there is nothing left
	// to cancel and cancel must not run a second time.
	let live = true;
	timeline.eventCallback("onComplete", () => {
		live = false;
	});

	const handle: EffectHandle = {
		blocking: timeline,
		persistent: false,
		skip(): void {
			if (live) {
				live = false;
				storeScreenEffect.cancel(id);
			}
			timeline.kill();
		}
	};
	return handle;
}
