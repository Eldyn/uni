import { gsap } from "gsap";
import type { RenderContext } from "../renderContext";
import type { AnimationStep } from "../types";

const DEFAULT_HEIGHT = 1.5;
const DEFAULT_DURATION = 0.6;
const DEFAULT_EASE = "power1.inOut";

function numberIn(value: unknown, fallback: number, min: number, max: number): number {
	return typeof value === "number" && Number.isFinite(value)
		? Math.min(Math.max(value, min), max)
		: fallback;
}

function positionOf(value: unknown): [number, number, number] {
	if (!Array.isArray(value) || value.length < 3) return [0, 0, 0];
	return [
		typeof value[0] === "number" ? value[0] : 0,
		typeof value[1] === "number" ? value[1] : 0,
		typeof value[2] === "number" ? value[2] : 0
	];
}

function anchorOf(
	ctx: RenderContext,
	name: string,
	target: string
): [number, number, number] | null {
	try {
		return ctx.resolveAnchor(name);
	} catch {
		console.warn(`moveEntity step: anchor "${name}" for "${target}" did not resolve — skipped.`);
		return null;
	}
}

/** Moves a live entity along an arc to a named anchor. Blocking: the beat
 *  waits for the flight, then the next beat can explode or despawn it. */
export function moveEntityRenderer(step: AnimationStep, ctx: RenderContext): gsap.core.Timeline {
	const runtime = ctx.entityRuntime;
	const entity = runtime?.resolve(step.target);
	if (!runtime || !entity) {
		console.warn(
			`moveEntity step: target "${step.target}" did not resolve to an entity — skipped.`
		);
		return gsap.timeline();
	}
	const payload = step.payload ?? {};
	const to = payload.to;
	if (typeof to !== "string" || to.length === 0) {
		console.warn(`moveEntity step: no payload.to for target "${step.target}" — skipped.`);
		return gsap.timeline();
	}
	const end = anchorOf(ctx, to, step.target);
	if (end === null) return gsap.timeline();
	const from = typeof payload.from === "string" ? anchorOf(ctx, payload.from, step.target) : null;
	if (payload.from !== undefined && from === null) return gsap.timeline();
	const start = from ?? positionOf(entity.state.position);
	const duration = numberIn(payload.duration, DEFAULT_DURATION, 0.05, 5);
	const height = numberIn(payload.height, DEFAULT_HEIGHT, 0, 10);
	const ease = typeof payload.ease === "string" ? payload.ease : DEFAULT_EASE;

	const position = { x: start[0], y: start[1], z: start[2] };
	const write = (): void => {
		runtime.setState(entity.instanceId, { position: [position.x, position.y, position.z] });
	};
	write();

	const timeline = gsap.timeline();
	timeline.to(position, { x: end[0], z: end[2], duration, ease, onUpdate: write }, 0);
	timeline.to(
		position,
		{
			y: Math.max(start[1], end[1]) + height,
			duration: duration / 2,
			ease: "power1.out",
			onUpdate: write
		},
		0
	);
	timeline.to(
		position,
		{ y: end[1], duration: duration / 2, ease: "power1.in", onUpdate: write },
		duration / 2
	);
	return timeline;
}
