/**
 * @file modelPlayback.ts
 * @brief Pure clip selection and world-size fit for a mod model.
 *
 * Kept free of the loader and the renderer so the rules are testable without
 * WebGL. An unknown clip is not an error: the model stays posed and plays
 * nothing, because a wrong clip is worse than a still frame.
 */

import type { AnimationClip } from "three";

export type ModelLoop = "repeat" | "once";

export interface ModelPlayback {
	loop: ModelLoop;
	speed: number;
	fade: number;
}

export const DEFAULT_MODEL_FADE = 0.15;

function clamp(value: unknown, min: number, max: number, fallback: number): number {
	return typeof value === "number" && Number.isFinite(value)
		? Math.min(Math.max(value, min), max)
		: fallback;
}

export function parseModelPlayback(loop: unknown, speed: unknown, fade: unknown): ModelPlayback {
	return {
		loop: loop === "once" ? "once" : "repeat",
		speed: clamp(speed, 0, 4, 1),
		fade: clamp(fade, 0, 1, DEFAULT_MODEL_FADE)
	};
}

export function selectClip(
	clips: readonly AnimationClip[],
	name: string | undefined
): AnimationClip | null {
	if (name === undefined) return null;
	return clips.find((clip) => clip.name === name) ?? null;
}

export function fitScale(size: { x: number; y: number; z: number }, target: number): number {
	const largest = Math.max(size.x, size.y, size.z);
	if (!Number.isFinite(largest) || largest <= 0) return 1;
	if (!Number.isFinite(target) || target <= 0) return 1;
	return target / largest;
}
