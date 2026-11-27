/**
 * @file entityVisual.ts
 * @brief Pure mapping from an entity's `visual.*` component to a drawable
 *        presentation, plus its per-tick pose.
 *
 * The runtime stores state as a mutable bag; this module is the only place
 * that gives the renderer a typed shape. No DOM or three.js import, so the
 * rules are testable without WebGL.
 */

import { contentHashFromUrl, isVerifiableHash } from "../assetHash";
import { parseShaderParams } from "$components/game/fx/modShader";
import { parseModelPlayback, type ModelPlayback } from "$components/game/three/modelPlayback";
import type { Entity, Vec3 } from "./registry";
import { parseSpriteSheet, type SpriteSheet } from "./spriteSheet";
import { readNumber, readVec3 } from "./systems/util";

/** @brief What the entity layer should draw for one entity. */
export type EntityVisual =
	| { kind: "emoji"; glyph: string; size: number }
	| {
			kind: "sprite";
			/**
			 * Resolved asset URL when the server supplied one, else a legacy
			 * same-origin URL whose trailing segment pins the content hash. A
			 * bare authored token is not an address and is never stored here.
			 */
			url: string;
			/**
			 * Server-declared SHA-256 (even-length 16-64 hex, or base64url).
			 * Absent when the URL suffix is the only pin, or when the declared
			 * value is not a shape the verifier understands.
			 */
			hash?: string;
			size: number;
			/** Optional frame grid; absent means one static image. */
			sheet?: SpriteSheet;
			/** Authored clip name for the sheet. */
			animation?: string;
	  }
	| {
			kind: "model";
			/** Server-resolved asset URL. A bare authored token is never stored. */
			url: string;
			/** Server-declared content hash; absent when the URL suffix pins it. */
			hash?: string;
			/** Largest bounding-box dimension in world units. */
			size: number;
			/** Named clip, already overridden by the bound outcome descriptor. */
			animation?: string;
			/** Loop, speed and crossfade for the selected clip. */
			playback: ModelPlayback;
	  }
	| {
			kind: "shader";
			/** Server-resolved shader URL. A bare authored token is never stored. */
			url: string;
			/** Server-declared content hash; absent when the URL suffix pins it. */
			hash?: string;
			/** Billboard side length in world units. */
			size: number;
			/** Authored `uParams` rows, already clamped. */
			params: number[][];
			/** Server-resolved sprite the shader samples as `face`; absent
			 *  means a 1x1 white face. */
			face?: { url: string; hash?: string };
	  }
	| null;

export const DEFAULT_EMOJI_SIZE = 0.4;
export const DEFAULT_SPRITE_SIZE = 1;
export const DEFAULT_MODEL_SIZE = 1;
export const DEFAULT_SHADER_SIZE = 1;

function nonEmptyString(value: unknown): string | undefined {
	return typeof value === "string" && value.length > 0 ? value : undefined;
}

function positive(value: unknown, fallback: number): number {
	return typeof value === "number" && Number.isFinite(value) && value > 0 ? value : fallback;
}

/**
 * @brief The drawable visual, or null when the entity has none this slice
 *        understands.
 *
 * Emoji wins over sprite if both are present; the semantic validator allows
 * only one visual family per entity, so that is a tolerance, not a contract.
 * A model is drawn only when the server resolved its URL;
 * `entity.state.outcome.animation` wins over the authored clip.
 */
export function entityVisual(entity: Entity): EntityVisual {
	const emoji = entity.components["visual.emoji"] as
		{ glyph?: unknown; size?: unknown } | undefined;
	const glyph = nonEmptyString(emoji?.glyph);
	if (glyph !== undefined) {
		return { kind: "emoji", glyph, size: positive(emoji?.size, DEFAULT_EMOJI_SIZE) };
	}

	const sprite = entity.components["visual.sprite"] as
		{ sprite?: unknown; url?: unknown; hash?: unknown; size?: unknown } | undefined;
	const resolvedUrl = nonEmptyString(sprite?.url);
	const authored = nonEmptyString(sprite?.sprite);
	// A bare authored token is not an address; only a legacy URL carrying a
	// content-hash suffix may be fetched.
	const legacyUrl =
		authored !== undefined && contentHashFromUrl(authored) !== null ? authored : undefined;
	const url = resolvedUrl ?? legacyUrl;
	if (url !== undefined) {
		const declaredHash = nonEmptyString(sprite?.hash);
		const hash =
			declaredHash !== undefined && isVerifiableHash(declaredHash) ? declaredHash : undefined;
		const size = positive(sprite?.size, DEFAULT_SPRITE_SIZE);
		const sheet = parseSpriteSheet(sprite?.sheet);
		const animation = nonEmptyString(sprite?.animation);
		return {
			kind: "sprite",
			url,
			size,
			...(hash === undefined ? {} : { hash }),
			...(sheet === null ? {} : { sheet }),
			...(animation === undefined ? {} : { animation })
		};
	}

	const shader = entity.components["visual.shader"] as
		| {
				shader?: unknown;
				url?: unknown;
				hash?: unknown;
				size?: unknown;
				parameters?: unknown;
				face_url?: unknown;
				face_hash?: unknown;
		  }
		| undefined;
	const shaderUrl = nonEmptyString(shader?.url);
	if (shaderUrl !== undefined) {
		const declaredHash = nonEmptyString(shader?.hash);
		const hash =
			declaredHash !== undefined && isVerifiableHash(declaredHash) ? declaredHash : undefined;
		const faceUrl = nonEmptyString(shader?.face_url);
		const declaredFaceHash = nonEmptyString(shader?.face_hash);
		const faceHash =
			declaredFaceHash !== undefined && isVerifiableHash(declaredFaceHash)
				? declaredFaceHash
				: undefined;
		return {
			kind: "shader",
			url: shaderUrl,
			size: positive(shader?.size, DEFAULT_SHADER_SIZE),
			params: parseShaderParams(shader?.parameters),
			...(hash === undefined ? {} : { hash }),
			...(faceUrl === undefined
				? {}
				: { face: { url: faceUrl, ...(faceHash === undefined ? {} : { hash: faceHash }) } })
		};
	}

	const model = entity.components["visual.model"] as
		| {
				model?: unknown;
				animation?: unknown;
				animation_loop?: unknown;
				animation_speed?: unknown;
				animation_fade?: unknown;
				size?: unknown;
				url?: unknown;
				hash?: unknown;
		  }
		| undefined;
	const modelUrl = nonEmptyString(model?.url);
	if (modelUrl !== undefined) {
		const declaredHash = nonEmptyString(model?.hash);
		const hash =
			declaredHash !== undefined && isVerifiableHash(declaredHash) ? declaredHash : undefined;
		const outcome = entity.state.outcome as
			| {
					animation?: unknown;
					animation_loop?: unknown;
					animation_speed?: unknown;
					animation_fade?: unknown;
			  }
			| undefined;
		const animation = nonEmptyString(outcome?.animation) ?? nonEmptyString(model?.animation);
		const playback = parseModelPlayback(
			outcome?.animation_loop ?? model?.animation_loop,
			outcome?.animation_speed ?? model?.animation_speed,
			outcome?.animation_fade ?? model?.animation_fade
		);
		const size = positive(model?.size, DEFAULT_MODEL_SIZE);
		return {
			kind: "model",
			url: modelUrl,
			size,
			playback,
			...(hash === undefined ? {} : { hash }),
			...(animation === undefined ? {} : { animation })
		};
	}

	return null;
}

/** @brief Position and axis rotation the renderer applies each tick. */
export interface EntityPose {
	/** Board-local, pre-yaw: `EntityLayer`'s parent group applies the
	 *  spectator board yaw, so the pose is never rotated here. */
	position: Vec3;
	/** Euler radians; only the system's spin axis is set. */
	rotation: Vec3;
	/** Uniform scale; 1 when the state carries none. */
	scale: number;
}

/** Scale clamp, so a bad state cannot blow the quad up or invert it. */
const MIN_POSE_SCALE = 0;
const MAX_POSE_SCALE = 8;

/**
 * @brief Read one entity's pose from its state.
 *
 * `offset` is the jitter/oscillate channel and is added to `position`; `angle`
 * is radians around `spinAxis` (`y` when absent); `scale` is uniform, 1 when
 * absent, clamped to 0..8. The result stays in the
 * board's unrotated frame — the rotating board group above `EntityLayer`
 * supplies the spectator yaw.
 */
export function entityPose(entity: Entity): EntityPose {
	const position = readVec3(entity.state.position, [0, 0, 0]);
	const offset = readVec3(entity.state.offset, [0, 0, 0]);
	const angle = readNumber(entity.state.angle, 0);
	const rotation: Vec3 = [0, 0, 0];
	const axis =
		entity.state.spinAxis === "x" || entity.state.spinAxis === "z" ? entity.state.spinAxis : "y";
	rotation[axis === "x" ? 0 : axis === "z" ? 2 : 1] = angle;
	const scale = Math.min(
		Math.max(readNumber(entity.state.scale, 1), MIN_POSE_SCALE),
		MAX_POSE_SCALE
	);
	return {
		position: [position[0] + offset[0], position[1] + offset[1], position[2] + offset[2]],
		rotation,
		scale
	};
}
