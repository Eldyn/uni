/**
 * @file animationRequest.ts
 * @brief Validate and clamp one `animate` payload.
 *
 * The payload is authored in a mod binding. An invalid clip name or a
 * non-object payload is a warn-and-skip at the renderer; the pure parser only
 * reports null so the caller owns the warning.
 */

import { parseModelPlayback, type ModelLoop } from "../three/modelPlayback";

export interface AnimationPayload {
	clip: string;
	loop: ModelLoop;
	speed: number;
	fade: number;
	restart: boolean;
}

/** Stored on `entity.state.animation`. The monotonic token marks a new request. */
export interface AnimationRequest {
	name: string;
	loop: ModelLoop;
	speed: number;
	fade: number;
	token: number;
}

export function parseAnimationPayload(payload: unknown): AnimationPayload | null {
	if (payload === null || typeof payload !== "object") return null;
	const raw = payload as Record<string, unknown>;
	const clip = raw.clip;
	if (typeof clip !== "string" || clip.length === 0 || clip.length > 64) return null;
	const playback = parseModelPlayback(raw.loop, raw.speed, raw.fade);
	return {
		clip,
		loop: playback.loop,
		speed: playback.speed,
		fade: playback.fade,
		restart: raw.restart !== false
	};
}
