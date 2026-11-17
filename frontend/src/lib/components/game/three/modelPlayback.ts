/**
 * @file modelPlayback.ts
 * @brief Pure clip selection and world-size fit for a mod model.
 *
 * Kept free of the loader and the renderer so the rules are testable without
 * WebGL. An unknown clip is not an error: the model stays posed and plays
 * nothing, because a wrong clip is worse than a still frame.
 */

import type { AnimationClip } from "three";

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
