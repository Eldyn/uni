/**
 * @file modShader.ts
 * @brief Pure assembly of a mod fragment shader and the parameter contract.
 *
 * A mod ships only a fragment body that defines
 * `vec4 modFragment(vec2 uv, vec4 face)`. The engine owns the vertex stage,
 * the uniform prelude, the face sampler and `main`, so a mod cannot declare
 * `#version`, use extensions or replace the entry point. Nothing here touches
 * three.js, Svelte or the DOM; the material factories consume the strings.
 */

import { FRAGMENT_UNIFORM_PRELUDE, MOD_PARAM_SLOTS } from "./uniformAbi";

/** Vertex stage shared by card faces and entity quads: a plain quad. */
export const SHADER_VERTEX = `
varying vec2 vUv;

void main() {
    vUv = uv;
    gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0);
}
`;

/** The face is upright in `uv`; the active atlas rect is applied here. */
const FACE_HELPERS = `
varying vec2 vUv;
uniform sampler2D uFace;
uniform vec4 uFaceRect;
uniform float uTurned;
uniform vec4 uCardTint;

vec4 sampleFace() {
    vec2 baseUv = vec2(uTurned > 0.5 ? 1.0 - vUv.x : vUv.x, vUv.y);
    return texture2D(uFace, uFaceRect.xy + baseUv * uFaceRect.zw);
}
`;

/** Runs the mod body, applies the card's tint/opacity, then the standard alpha
 *  test. The 0.5 matches `CARD_ALPHA_TEST`; the atlas supplies the
 *  rounded-corner alpha. */
const ENGINE_MAIN = `
void main() {
    vec4 diffuseColor = modFragment(vUv, sampleFace());
    diffuseColor *= uCardTint;
    if (diffuseColor.a < 0.5) discard;
    gl_FragColor = diffuseColor;
}
`;

const MAX_PARAM_ROWS = MOD_PARAM_SLOTS;
const MAX_PARAM_COMPONENTS = 4;

/** Fail-closed marker for a hash that reached the GPU and did not compile. */
const failedHashes = new Set<string>();

export function markShaderFailed(hash: string): void {
	failedHashes.add(hash);
}

export function shaderFailed(hash: string): boolean {
	return failedHashes.has(hash);
}

export function clearShaderFailures(): void {
	failedHashes.clear();
}

/** Rows of at most four finite numbers, at most eight rows. */
export function parseShaderParams(value: unknown): number[][] {
	if (!Array.isArray(value)) return [];
	const rows: number[][] = [];
	for (const rawRow of value.slice(0, MAX_PARAM_ROWS)) {
		if (!Array.isArray(rawRow)) continue;
		const row: number[] = [];
		for (const raw of rawRow.slice(0, MAX_PARAM_COMPONENTS)) {
			const value = typeof raw === "number" && Number.isFinite(raw) ? raw : 0;
			row.push(value);
		}
		rows.push(row);
	}
	return rows;
}

/**
 * @brief Builds the final fragment shader: prelude, face sampler, mod body,
 *        engine main. The mod body must define `modFragment`.
 */
export function assembleFragmentShader(source: string): string {
	return [FRAGMENT_UNIFORM_PRELUDE, FACE_HELPERS, source, ENGINE_MAIN].join("\n");
}
