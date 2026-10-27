/**
 * @file cameraImpulse.ts
 * @brief Shared camera-impulse vocabulary and its defensive parser.
 *
 * Three entity components speak it: `camera.shake`, `camera.zoom` and
 * `camera.punch`. Every one of them is a single transient impulse with its
 * own envelope, so the vocabulary is just "which kind" plus the few numbers
 * that kind needs.
 *
 * The params are mod-authored, so the parser accepts `unknown`, never throws,
 * and always returns a fully-defaulted, clamped descriptor — a malformed
 * impulse degrades to a harmless nudge instead of wedging the camera.
 *
 * Pure: no three.js, no Svelte, no DOM. The envelope helpers are plain
 * functions of `(impulse, progress)` so the motion can be unit-tested
 * without a renderer.
 */

import { cameraPunchOffset, type CameraOffset } from "$components/game/layout/cameraRig";

/** Which impulse a descriptor is. Mirrors the `camera.*` component names. */
export type CameraImpulseKind = "shake" | "zoom" | "punch";

/** The direction a punch pushes the camera. `view` follows the camera axis. */
export type CameraPunchAxis = "view" | "x" | "y" | "z";

/** A lateral camera shake: a decaying vibration of `hz` cycles per second. */
export interface CameraShake {
	kind: "shake";
	/** Peak lateral displacement in world units; 0..1. */
	intensity: number;
	/** Shake duration in seconds; always > 0. */
	duration: number;
	/** Oscillation frequency in hertz; 1..60. */
	hz: number;
}

/** A camera zoom: a dolly that eases in and back out over `duration`. */
export interface CameraZoom {
	kind: "zoom";
	/** Zoom multiplier; above 1 zooms in. Clamped to 0.5..2. */
	factor: number;
	/** Zoom duration in seconds; always > 0. */
	duration: number;
}

/** A camera punch: a shove along `axis` that attacks and settles. */
export interface CameraPunch {
	kind: "punch";
	/** Direction of the shove. */
	axis: CameraPunchAxis;
	/** Push distance in world units; 0..2. */
	strength: number;
	/** Punch duration in seconds; always > 0. */
	duration: number;
}

/** One parsed camera impulse. Every field is present and in range. */
export type CameraImpulse = CameraShake | CameraZoom | CameraPunch;

/** The value every omitted or unusable field falls back to. */
export const CAMERA_IMPULSE_DEFAULTS = Object.freeze({
	shake: Object.freeze({
		intensity: 0.25,
		duration: 0.35,
		hz: 18
	}),
	zoom: Object.freeze({
		factor: 1.15,
		duration: 0.5
	}),
	punch: Object.freeze({
		axis: "view" as CameraPunchAxis,
		strength: 0.35,
		duration: 0.3
	})
});

/** Accepted ranges. Durations clamp to a small positive floor, not to zero. */
export const CAMERA_IMPULSE_LIMITS = Object.freeze({
	intensityMin: 0,
	intensityMax: 1,
	durationMin: 0.01,
	hzMin: 1,
	hzMax: 60,
	zoomFactorMin: 0.5,
	zoomFactorMax: 2,
	punchStrengthMin: 0,
	punchStrengthMax: 2
});

/** The axes a punch may name, in the order the schema lists them. */
const PUNCH_AXES: readonly CameraPunchAxis[] = ["view", "x", "y", "z"];

/** Fraction of the punch spent attacking; the rest settles back to rest. */
const PUNCH_ATTACK = 0.3;

function isRecord(value: unknown): value is Record<string, unknown> {
	return typeof value === "object" && value !== null && !Array.isArray(value);
}

/** A finite number, or the fallback for anything else (NaN, Infinity, strings). */
function finiteOr(value: unknown, fallback: number): number {
	return typeof value === "number" && Number.isFinite(value) ? value : fallback;
}

function clamp(value: number, min: number, max: number): number {
	return Math.min(max, Math.max(min, value));
}

/** Progress inside the impulse; anything outside 0..1 is pinned to its edge. */
function clampProgress(progress: number): number {
	if (!Number.isFinite(progress)) return 0;
	return clamp(progress, 0, 1);
}

/**
 * @brief Resolves the impulse kind from a bare kind or a component name.
 *
 * The entity registry names components `camera.shake`, while the runtime
 * talks about the bare kind, so both spellings resolve to the same kind.
 */
function resolveKind(kind: unknown): CameraImpulseKind | null {
	if (typeof kind !== "string") return null;
	const bare = kind.startsWith("camera.") ? kind.slice("camera.".length) : kind;
	if (bare === "shake" || bare === "zoom" || bare === "punch") return bare;
	return null;
}

function parseShake(raw: Record<string, unknown>): CameraShake {
	const { intensityMin, intensityMax, durationMin, hzMin, hzMax } = CAMERA_IMPULSE_LIMITS;
	const { intensity, duration, hz } = CAMERA_IMPULSE_DEFAULTS.shake;
	return {
		kind: "shake",
		intensity: clamp(finiteOr(raw.intensity, intensity), intensityMin, intensityMax),
		duration: Math.max(durationMin, finiteOr(raw.duration, duration)),
		hz: clamp(finiteOr(raw.hz, hz), hzMin, hzMax)
	};
}

function parseZoom(raw: Record<string, unknown>): CameraZoom {
	const { durationMin, zoomFactorMin, zoomFactorMax } = CAMERA_IMPULSE_LIMITS;
	const { factor, duration } = CAMERA_IMPULSE_DEFAULTS.zoom;
	return {
		kind: "zoom",
		factor: clamp(finiteOr(raw.factor, factor), zoomFactorMin, zoomFactorMax),
		duration: Math.max(durationMin, finiteOr(raw.duration, duration))
	};
}

function parsePunch(raw: Record<string, unknown>): CameraPunch {
	const { durationMin, punchStrengthMin, punchStrengthMax } = CAMERA_IMPULSE_LIMITS;
	const { axis, strength, duration } = CAMERA_IMPULSE_DEFAULTS.punch;
	const parsedAxis = PUNCH_AXES.find((candidate) => candidate === raw.axis);
	return {
		kind: "punch",
		axis: parsedAxis ?? axis,
		strength: clamp(finiteOr(raw.strength, strength), punchStrengthMin, punchStrengthMax),
		duration: Math.max(durationMin, finiteOr(raw.duration, duration))
	};
}

/**
 * @brief Parses one camera impulse into a fully-defaulted, clamped descriptor.
 *
 * Returns `null` when `kind` is not one of the three camera kinds or `raw`
 * is not a plain object (null, primitives, arrays), so a caller can tell
 * "no impulse configured" from "impulse with defaults". A present but
 * malformed field keeps the default; out-of-range numbers clamp; an axis
 * outside the vocabulary falls back to `view`.
 */
export function parseCameraImpulse(kind: unknown, raw: unknown): CameraImpulse | null {
	if (!isRecord(raw)) return null;
	switch (resolveKind(kind)) {
		case "shake":
			return parseShake(raw);
		case "zoom":
			return parseZoom(raw);
		case "punch":
			return parsePunch(raw);
		default:
			return null;
	}
}

/**
 * @brief The lateral displacement of a shake at `progress` (0..1).
 *
 * The carrier is a deterministic sum of sines — no randomness, so the same
 * impulse always shakes the same way — and the amplitude decays linearly to
 * zero, so the camera is back on its mark when the impulse ends.
 */
export function shakeOffset(impulse: CameraShake, progress: number): CameraOffset {
	const t = clampProgress(progress);
	const phase = 2 * Math.PI * impulse.hz * impulse.duration * t;
	const carrier = (Math.sin(phase) + 0.5 * Math.sin(2 * phase)) / 1.5;
	const amplitude = impulse.intensity * (1 - t);
	return { x: carrier * amplitude, y: 0, z: 0 };
}

/** Ease-out: fast at first, settling to the target without a visible stop. */
function easeOut(t: number): number {
	return 1 - (1 - t) * (1 - t);
}

/**
 * @brief The world-space displacement of a punch at `progress` (0..1).
 *
 * The punch attacks over the first 30 % of its duration and settles back to
 * rest over the rest, so it starts and ends on the camera's mark. `view`
 * dollies toward the table along the camera axis; the other axes push along
 * that world axis.
 */
export function punchOffset(impulse: CameraPunch, progress: number): CameraOffset {
	const t = clampProgress(progress);
	const envelope =
		t <= PUNCH_ATTACK
			? easeOut(t / PUNCH_ATTACK)
			: 1 - easeOut((t - PUNCH_ATTACK) / (1 - PUNCH_ATTACK));
	const distance = impulse.strength * envelope;
	switch (impulse.axis) {
		case "x":
			return { x: distance, y: 0, z: 0 };
		case "y":
			return { x: 0, y: distance, z: 0 };
		case "z":
			return { x: 0, y: 0, z: distance };
		default:
			// `view` dollies toward the table along the camera axis.
			return cameraPunchOffset(distance);
	}
}

/**
 * @brief The zoom multiplier at `progress` (0..1).
 *
 * The zoom follows `sin(pi * progress)`: it eases in, peaks mid-impulse and
 * eases back out, so the camera ends where it started.
 */
export function zoomFactorAt(impulse: CameraZoom, progress: number): number {
	const t = clampProgress(progress);
	return 1 + (impulse.factor - 1) * Math.sin(Math.PI * t);
}
