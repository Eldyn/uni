/**
 * @file cardShaderMaterial.ts
 * @brief Builds the `ShaderMaterial` a card face uses for a mod shader.
 *
 * The material owns the engine uniform block plus `uFace`, `uFaceRect` and
 * `uTurned`. The card renderer supplies the atlas page and the active atlas
 * rect every frame; `materialEffect` writes the `uParams` rows through the
 * store, and `updateCardShaderFrame` copies them in.
 */

import { DoubleSide, ShaderMaterial, type Texture, Vector4 } from "three";
import {
	createUniformBlock,
	setParams,
	updateUniformBlock,
	type UniformBlock,
	type UniformFrame,
	type Vec3Tuple
} from "$components/game/fx/uniformAbi";
import { assembleFragmentShader, SHADER_VERTEX } from "$components/game/fx/modShader";

export const CARD_SHADER_PROGRAM_PREFIX = "CardModShader_";

/** One frame of card state, written into the live uniforms in place. */
export interface CardShaderFrame extends UniformFrame {
	uAge: number;
	params?: number[][];
	/** Card colour/dim/brightness multiplier, applied after the mod body. */
	tint?: Vec3Tuple;
	opacity?: number;
	faceRect?: { x: number; y: number; z: number; w: number };
	turned?: boolean;
}

export interface CardShaderMaterialOptions {
	source: string;
	/** Stable identity for the program cache: the verified content hash. */
	hash: string;
	face: Texture;
	params: number[][];
}

export function createCardShaderMaterial(options: CardShaderMaterialOptions): ShaderMaterial {
	const uniforms = {
		...createUniformBlock(),
		uFace: { value: options.face as Texture | null },
		uFaceRect: { value: new Vector4(0, 0, 1, 1) },
		uTurned: { value: 0 }
	};
	setParams(uniforms, options.params);

	const material = new ShaderMaterial({
		vertexShader: SHADER_VERTEX,
		fragmentShader: assembleFragmentShader(options.source),
		uniforms,
		transparent: true,
		toneMapped: false,
		side: DoubleSide
	});
	material.customProgramCacheKey = () => `${CARD_SHADER_PROGRAM_PREFIX}${options.hash}`;
	material.userData.hash = options.hash;
	material.userData.params = options.params;
	return material;
}

/** Copies one frame into the material: clock, params, tint, face rect. */
export function updateCardShaderFrame(material: ShaderMaterial, frame: CardShaderFrame): void {
	const uniforms = material.uniforms as Record<string, { value: unknown }> & UniformBlock;
	updateUniformBlock(uniforms, frame);
	if (frame.params !== undefined) setParams(uniforms, frame.params);

	const tint = uniforms.uCardTint.value;
	if (frame.tint !== undefined) {
		tint.set(frame.tint[0], frame.tint[1], frame.tint[2], tint.w);
	}
	if (frame.opacity !== undefined) tint.w = frame.opacity;

	const rect = uniforms.uFaceRect.value as Vector4 | undefined;
	if (rect !== undefined && frame.faceRect !== undefined) {
		rect.set(frame.faceRect.x, frame.faceRect.y, frame.faceRect.z, frame.faceRect.w);
	}
	if (frame.turned !== undefined) uniforms.uTurned.value = frame.turned ? 1 : 0;
}
