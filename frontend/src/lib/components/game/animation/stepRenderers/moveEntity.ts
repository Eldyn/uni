import { gsap } from "gsap";
import type { EffectHandle } from "../effectHandle";
import type { RenderContext } from "../renderContext";
import type { AnimationStep } from "../types";

const DEFAULT_HEIGHT = 1.5;
const DEFAULT_DURATION = 0.6;
const DEFAULT_EASE = "power1.inOut";
const MAX_SPIN_DEG = 3600;
const MAX_SCALE = 8;
const MAX_OFFSET = 10;
const SPIN_AXES = new Set(["x", "y", "z"]);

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

function offsetOf(value: unknown): [number, number, number] | null {
	if (!Array.isArray(value) || value.length !== 3) return null;
	const out: [number, number, number] = [0, 0, 0];
	for (let axis = 0; axis < 3; axis++) {
		out[axis] = numberIn(value[axis], 0, -MAX_OFFSET, MAX_OFFSET);
	}
	return out;
}

function optionalNumber(value: unknown, min: number, max: number): number | undefined {
	return typeof value === "number" && Number.isFinite(value)
		? Math.min(Math.max(value, min), max)
		: undefined;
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

/**
 * Moves a live entity along an arc to a named anchor. Blocking: the beat
 * waits for the flight, then the next beat can explode or despawn it.
 *
 * Payload: `to` anchor, `from` anchor, `offset` [x,y,z] added to the end
 * (alone it moves relative to the start), `height`, `duration`, `ease`,
 * `arc: true` for one parabola over an eased progress, `spinDeg` turned
 * around `spinAxis` (x|y|z) across the flight, and `scaleFrom`/`scaleTo`.
 * Each tick writes `velocity`, so a shader can roll with the motion; the last
 * tick and a skip write a zero velocity.
 */
export function moveEntityRenderer(step: AnimationStep, ctx: RenderContext): EffectHandle {
	const runtime = ctx.entityRuntime;
	const entity = runtime?.resolve(step.target);
	if (!runtime || !entity) {
		console.warn(
			`moveEntity step: target "${step.target}" did not resolve to an entity — skipped.`
		);
		return { blocking: gsap.timeline(), persistent: false, skip: () => {} };
	}
	const payload = step.payload ?? {};
	const to = payload.to;
	const offset = offsetOf(payload.offset);
	if (payload.offset !== undefined && offset === null) {
		console.warn(`moveEntity step: payload.offset for "${step.target}" is not [x,y,z] — ignored.`);
	}
	const hasTo = typeof to === "string" && to.length > 0;
	if (!hasTo && offset === null) {
		console.warn(`moveEntity step: no payload.to for target "${step.target}" — skipped.`);
		return { blocking: gsap.timeline(), persistent: false, skip: () => {} };
	}
	const from = typeof payload.from === "string" ? anchorOf(ctx, payload.from, step.target) : null;
	if (payload.from !== undefined && from === null) {
		return { blocking: gsap.timeline(), persistent: false, skip: () => {} };
	}
	const start = from ?? positionOf(entity.state.position);
	const anchor = hasTo ? anchorOf(ctx, to, step.target) : start;
	if (anchor === null) return { blocking: gsap.timeline(), persistent: false, skip: () => {} };
	const shift = offset ?? [0, 0, 0];
	const end: [number, number, number] = [
		anchor[0] + shift[0],
		anchor[1] + shift[1],
		anchor[2] + shift[2]
	];
	const duration = numberIn(payload.duration, DEFAULT_DURATION, 0.05, 5);
	const height = numberIn(payload.height, DEFAULT_HEIGHT, 0, 10);
	const ease = typeof payload.ease === "string" ? payload.ease : DEFAULT_EASE;
	const parabola = payload.arc === true;
	const spin = (numberIn(payload.spinDeg, 0, -MAX_SPIN_DEG, MAX_SPIN_DEG) * Math.PI) / 180;
	const axis =
		typeof payload.spinAxis === "string" && SPIN_AXES.has(payload.spinAxis)
			? payload.spinAxis
			: undefined;
	const scaleTo = optionalNumber(payload.scaleTo, 0, MAX_SCALE);
	const authoredScaleFrom = optionalNumber(payload.scaleFrom, 0, MAX_SCALE);
	if (authoredScaleFrom !== undefined && scaleTo === undefined) {
		console.warn(
			`moveEntity step: payload.scaleFrom for "${step.target}" has no scaleTo — ignored.`
		);
	}
	const scaleFrom =
		(authoredScaleFrom !== undefined && scaleTo !== undefined ? authoredScaleFrom : undefined) ??
		(scaleTo === undefined ? undefined : numberIn(entity.state.scale, 1, 0, MAX_SCALE));
	const startAngle = numberIn(entity.state.angle, 0, -1e6, 1e6);

	const position = { x: start[0], y: start[1], z: start[2] };
	const motion = { progress: 0 };
	let last: [number, number, number] = [start[0], start[1], start[2]];
	let lastTime = 0;
	const timeline = gsap.timeline();

	const easeOf = (name: string): ((t: number) => number) => {
		const parsed = gsap.parseEase(name) as ((t: number) => number) | undefined;
		return typeof parsed === "function" ? parsed : (t: number) => t;
	};
	const flightEase = easeOf(ease);
	const riseEase = easeOf("power1.out");
	const fallEase = easeOf("power1.in");
	const peak = Math.max(start[1], end[1]) + height;

	const write = (): void => {
		// INFO: `clock` is linear time; the parabola runs on the eased value.
		const clock = motion.progress;
		const eased = flightEase(clock);
		position.x = start[0] + (end[0] - start[0]) * eased;
		position.z = start[2] + (end[2] - start[2]) * eased;
		if (parabola) {
			position.y = start[1] + (end[1] - start[1]) * eased + 4 * height * eased * (1 - eased);
		} else if (clock < 0.5) {
			position.y = start[1] + (peak - start[1]) * riseEase(clock * 2);
		} else {
			position.y = peak + (end[1] - peak) * fallEase(clock * 2 - 1);
		}
		if (clock >= 1) {
			position.x = end[0];
			position.y = end[1];
			position.z = end[2];
		}
		const now: [number, number, number] = [position.x, position.y, position.z];
		const time = timeline.time();
		const dt = time - lastTime;
		const patch: Record<string, unknown> = { position: now };
		if (clock >= 1) {
			patch.velocity = [0, 0, 0];
			last = now;
			lastTime = time;
		} else if (dt > 1e-4) {
			patch.velocity = [(now[0] - last[0]) / dt, (now[1] - last[1]) / dt, (now[2] - last[2]) / dt];
			last = now;
			lastTime = time;
		}
		if (spin !== 0) patch.angle = startAngle + spin * eased;
		if (scaleFrom !== undefined && scaleTo !== undefined) {
			patch.scale = scaleFrom + (scaleTo - scaleFrom) * eased;
		}
		runtime.setState(entity.instanceId, patch);
	};
	if (axis !== undefined) runtime.setState(entity.instanceId, { spinAxis: axis });
	write();

	timeline.eventCallback("onInterrupt", () => {
		runtime.setState(entity.instanceId, { velocity: [0, 0, 0] });
	});

	// INFO: one linear clock drives position, spin and scale, so every write
	//       in a tick sees the same pose.
	timeline.to(motion, { progress: 1, duration, ease: "none", onUpdate: write }, 0);
	return {
		blocking: timeline,
		persistent: false,
		skip(): void {
			motion.progress = 1;
			write();
		}
	};
}
