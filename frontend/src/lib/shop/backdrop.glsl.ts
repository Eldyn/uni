/**
 * @file backdrop.glsl.ts
 * @brief Fragment source for the Shop and My Collection backdrop, kept as a
 * string because GLSL has no module system and the component compiles it
 * directly.
 */

import bayerDither from "$lib/shaders/chunks/bayerDither.glsl?raw";

/** The card lattice moves up one cell per step. */
export const BACKDROP_DRIFT_STEP_S = 1;
/** One foil glint crosses the screen per period, then the cards rest. */
export const BACKDROP_GLINT_PERIOD_S = 18;
/** Share of the glint period the sweep takes; the rest is a pause. */
export const BACKDROP_GLINT_SWEEP_SHARE = 0.5;

/**
 * "Card drift": a staggered lattice of tilted card outlines that drifts up
 * one cell per step, with a thin foil glint that sweeps across the card
 * faces now and then. The canvas is one pixel per dither cell, so
 * gl_FragCoord is the cell. Every cell is exactly one of the two home
 * colors: the home Bayer matrix compares a per-cell hint share against the
 * threshold of that cell.
 *
 * Polarity: the empty field is always the base color and never dithers. Only
 * a card face (and the glint on it) adds the hint color, so the void stays
 * flat black at every dim. Card edges are base, so they read as a black
 * outline against the dithered face.
 *
 * uShade is the caller's dim share, clamped to BACKDROP_MAX_SHADE. It fades
 * the cards and never the field: a face compares FACE_LIGHT * (1 - uShade)
 * against the Bayer threshold, which is 0.5 at dim 0, 0.425 at dim 0.15
 * (Shop) and 0.275 at dim 0.45 (My Collection), or 8, 7 and 5 of the 16
 * matrix cells. A higher dim therefore means fainter cards. The glint keeps
 * GLINT_LIGHT * (1 - uShade / 2), so it stays visible at every dim. No cell
 * shows the hint color on more than 10 of 16 Bayer cells, so backdrop text
 * keeps its contrast.
 *
 * WebGL2 / GLSL ES 3.00. Alpha is always 1.0.
 */
export const BACKDROP_FRAGMENT_SOURCE = `#version 300 es
precision highp float;

uniform float uTime;
uniform vec2 uResolution;
uniform vec3 uBase;
uniform vec3 uHint;
uniform float uShade;

out vec4 fragColor;

const float DRIFT_STEP_S = ${BACKDROP_DRIFT_STEP_S.toFixed(1)};
const float GLINT_PERIOD_S = ${BACKDROP_GLINT_PERIOD_S.toFixed(1)};
const float GLINT_SWEEP_SHARE = ${BACKDROP_GLINT_SWEEP_SHARE.toFixed(2)};
const vec2 LATTICE_PITCH = vec2(22.0, 30.0);
const vec2 CARD_HALF_SIZE = vec2(6.0, 9.0);
const float CARD_CORNER = 2.0;
const float CARD_PRESENCE = 0.62;
const float MAX_TILT = 0.2;
const float GLINT_WIDTH = 4.0;
const float FACE_LIGHT = 0.5;
const float GLINT_LIGHT = 0.625;
const float MAX_HINT_SHARE = 0.625;

${bayerDither}

float cardHash(vec2 slot) {
	return fract(sin(dot(slot, vec2(127.1, 311.7))) * 43758.5453);
}

float roundedBox(vec2 point, vec2 halfSize, float corner) {
	vec2 outside = abs(point) - halfSize + corner;
	return length(max(outside, 0.0)) + min(max(outside.x, outside.y), 0.0) - corner;
}

void main() {
	vec2 cell = floor(gl_FragCoord.xy);
	float drift = floor(uTime / DRIFT_STEP_S);
	vec2 world = cell + 0.5 - vec2(0.0, drift);

	float column = floor(world.x / LATTICE_PITCH.x);
	float stagger = mod(column, 2.0) * 0.5 * LATTICE_PITCH.y;
	float row = floor((world.y + stagger) / LATTICE_PITCH.y);
	vec2 slot = vec2(column, row);
	vec2 local = vec2(world.x, world.y + stagger) - (slot + 0.5) * LATTICE_PITCH;

	float seed = cardHash(slot);
	float present = step(seed, CARD_PRESENCE);
	float tilt = (fract(seed * 7.13) * 2.0 - 1.0) * MAX_TILT;
	mat2 unrotate = mat2(cos(tilt), -sin(tilt), sin(tilt), cos(tilt));
	vec2 cardPoint = unrotate * local;

	float cardDistance = roundedBox(cardPoint, CARD_HALF_SIZE, CARD_CORNER);
	float face = present * step(cardDistance, -1.0);

	float sweep = fract(uTime / GLINT_PERIOD_S) / GLINT_SWEEP_SHARE;
	float diagonalSpan = uResolution.x + uResolution.y + 2.0 * GLINT_WIDTH;
	float glintCenter = sweep * diagonalSpan - GLINT_WIDTH;
	float glintBand = 1.0 - smoothstep(0.0, GLINT_WIDTH, abs(cell.x + cell.y - glintCenter));
	float glint = face * glintBand * step(sweep, 1.0);

	// INFO: the field adds no hint color, so the empty void never dithers.
	float faceLight = FACE_LIGHT * (1.0 - uShade);
	float glintLight = GLINT_LIGHT * (1.0 - 0.5 * uShade);
	float light = face * mix(faceLight, glintLight, glint);
	// INFO: the epsilon keeps the 0.0 Bayer cell off at light 0 (see home).
	float threshold = bayer4(cell) + 0.0001;
	float lit = step(threshold, clamp(light, 0.0, MAX_HINT_SHARE));
	fragColor = vec4(mix(uBase, uHint, lit), 1.0);
}
`;
