/**
 * @file backdrop.glsl.ts
 * @brief Fragment source for the Shop and My Collection backdrop, kept as a
 * string because GLSL has no module system and the component compiles it
 * directly.
 */

import bayerDither from "$lib/shaders/chunks/bayerDither.glsl?raw";
import {
	BACKDROP_CARD_COUNT,
	BACKDROP_POLE_COUNT,
	BACKDROP_TRAIL_ENABLED,
	BACKDROP_TRAIL_SAMPLES
} from "$lib/shop/backdropCards";

/**
 * Motion smear is off for now. When re-enabled, `false` draws solid
 * silhouette outlines and `true` the filled Bayer ghost.
 */
export const BACKDROP_TRAIL_DITHER = false;

/**
 * Bayer share for the orbit field lines: the fraction of dither cells the
 * line lights. Together with FIELD_LINE_WIDTH it sets how loud the lines are.
 */
export const BACKDROP_FIELD_LINE_SHARE = 0.45;

/**
 * "Card field": solid palette cards sweep large arcs around slowly drifting
 * magnetic poles. Four thin wavy field lines trace the orbits, and a
 * black-hole focal card carries a broad diffuse dither glow, in the palette
 * of bg_full.png: base, mid and hint.
 *
 * The card is solid two-tone. The face samples the whole 86x120 cell, so the
 * frame, corner pips and artwork are present; the sprite alpha is the
 * coverage, so the transparent margin stays void. The back maps its full
 * cell but takes the face cell's silhouette, so the glow shows through the
 * same corner cutouts. The trail and field lines are suppressed only on
 * opaque card pixels, so no ghost or line is trapped in a margin.
 *
 * The glow is a broad monotonic radial falloff around the hole (about 3-5x
 * the card half-height), stippled with the shared Bayer matrix: mid is the
 * dominant scattered light and hint appears near the core. There are no
 * rings.
 *
 * Motion smear is disabled at the shader level (`BACKDROP_TRAIL_ENABLED` in
 * backdropCards.ts); the pose/trail code remains for a later re-enable.
 *
 * WebGL2 / GLSL ES 3.00.
 */
export const BACKDROP_FRAGMENT_SOURCE = `#version 300 es
precision highp float;

#define TRAIL_ENABLED ${BACKDROP_TRAIL_ENABLED ? 1 : 0}

const int CARD_COUNT = ${BACKDROP_CARD_COUNT};
const int FIELD_LINE_COUNT = ${BACKDROP_POLE_COUNT};
const int SMEAR_SAMPLES = ${BACKDROP_TRAIL_SAMPLES};

uniform vec3 uBase;
uniform vec3 uMid;
uniform vec3 uHint;
uniform float uShade;
uniform sampler2D uCardBack;
uniform float uHasCardBack;
uniform sampler2D uCardFaces;
uniform int uFaceCount;
uniform int uFaceMask;
uniform vec4 uFaceUvRect;
uniform sampler2D uHole;
uniform float uHasHole;
uniform vec4 uCards[CARD_COUNT];
uniform vec4 uCardMotion[CARD_COUNT];
uniform vec4 uCardSize[CARD_COUNT];
uniform vec4 uOrbits[FIELD_LINE_COUNT];
uniform float uFieldLineShare;
uniform float uFieldPhase;
uniform vec2 uHoleCenter;
uniform vec2 uHoleHalfSize;
uniform vec2 uHoleRotation;
uniform float uHoleGlowRadius;
uniform float uHoleGlowStrength;
#if TRAIL_ENABLED
uniform vec4 uTrail[SMEAR_SAMPLES * CARD_COUNT];
uniform float uTrailLimit;
#endif

out vec4 fragColor;

const float PALETTE_EPSILON = 0.2;
const float DITHER_SCALE = 0.5;
const float CORNER_SHARE = 0.12;
const float EDGE_OUTLINE_SHARE = 0.34;
const float TRAIL_MIN_FLIP = 0.02;
const float TRAIL_RIM_SHARE = 0.07;
// INFO: line half-width in backing-store px; 2.75 is about 4-5 CSS px at 0.6x.
const float FIELD_LINE_WIDTH = 2.75;
const float FIELD_WAVE_AMPLITUDE = 0.035;
const float FIELD_WAVE_LOBES = 5.0;
const float GLOW_MID_SHARE = 0.85;
const float GLOW_HINT_SHARE = 0.45;
const float GLOW_CORE_SHARE = 0.55;

${bayerDither}

float roundedBox(vec2 point, vec2 halfSize, float corner) {
	vec2 outside = abs(point) - halfSize + corner;
	return length(max(outside, 0.0)) + min(max(outside.x, outside.y), 0.0) - corner;
}

float proceduralBackHint(vec2 point, vec2 halfSize) {
	float edge = max(abs(point.x) / halfSize.x, abs(point.y) / halfSize.y);
	float rim = 1.0 - edge;
	float outline = step(rim, 0.05);
	float frame = step(rim, 0.12) * (1.0 - outline);
	vec2 weave = abs(fract(point / (halfSize * 0.55)) - 0.5);
	float motif = step(0.5, max(weave.x, weave.y));
	return (1.0 - outline) * (frame + (1.0 - frame) * motif);
}

float proceduralHoleHint(vec2 point, vec2 halfSize) {
	vec2 q = point / halfSize;
	float radius = length(q);
	float core = step(radius, 0.34);
	float rim = step(0.58, radius) * step(radius, 0.72);
	return 1.0 - max(core, rim);
}

/** Coverage and hint for one sprite texel: alpha keeps the silhouette. */
vec2 texelInk(vec4 texel) {
	float opaque = step(0.5, texel.a);
	float hint = step(PALETTE_EPSILON, length(texel.rgb - uBase));
	return vec2(opaque, opaque * hint);
}

bool faceReady(int face) {
	return ((uFaceMask >> face) & 1) == 1;
}

vec2 faceInk(vec2 point, vec2 halfSize, int face) {
	vec2 cardUv = clamp(
		vec2(0.5 + point.x / (2.0 * halfSize.x), 0.5 - point.y / (2.0 * halfSize.y)),
		0.002,
		0.998
	);
	vec2 cellUv = uFaceUvRect.xy + cardUv * uFaceUvRect.zw;
	float faceCount = float(max(uFaceCount, 1));
	float atlasX = (float(face) + clamp(cellUv.x, 0.005, 0.995)) / faceCount;
	return texelInk(texture(uCardFaces, vec2(atlasX, clamp(cellUv.y, 0.005, 0.995))));
}

/** The face cell alpha at the same card UV; the front silhouette. */
float faceAlpha(vec2 point, vec2 halfSize, int face) {
	vec2 cardUv = clamp(
		vec2(0.5 + point.x / (2.0 * halfSize.x), 0.5 - point.y / (2.0 * halfSize.y)),
		0.002,
		0.998
	);
	vec2 cellUv = uFaceUvRect.xy + cardUv * uFaceUvRect.zw;
	float faceCount = float(max(uFaceCount, 1));
	float atlasX = (float(face) + clamp(cellUv.x, 0.005, 0.995)) / faceCount;
	return step(0.5, texture(uCardFaces, vec2(atlasX, clamp(cellUv.y, 0.005, 0.995))).a);
}

/** Shared rounded card silhouette for procedural fallbacks. */
float silhouetteCoverage(vec2 point, vec2 halfSize) {
	float corner = min(halfSize.x, halfSize.y) * CORNER_SHARE;
	return step(roundedBox(point, halfSize, corner), 0.0);
}

/**
 * The back shares the front face cell's silhouette, so its transparent
 * corner notches let the glow and field lines through. When that face cell is
 * not ready the shared rounded silhouette stands in, never a full rectangle.
 */
vec2 backInk(vec2 point, vec2 halfSize, int face) {
	vec2 cardUv = clamp(
		vec2(0.5 + point.x / (2.0 * halfSize.x), 0.5 - point.y / (2.0 * halfSize.y)),
		0.005,
		0.995
	);
	vec4 texel = texture(uCardBack, cardUv);
	float coverage = faceReady(face)
		? faceAlpha(point, halfSize, face)
		: silhouetteCoverage(point, halfSize);
	float hint = step(PALETTE_EPSILON, length(texel.rgb - uBase)) * step(0.5, texel.a);
	return vec2(coverage, coverage * hint);
}

vec2 cardInk(vec2 point, vec2 halfSize, int face, float flip) {
	if (flip >= 0.0) {
		if (faceReady(face)) return faceInk(point, halfSize, face);
		return vec2(silhouetteCoverage(point, halfSize), 1.0);
	}
	if (uHasCardBack > 0.5) return backInk(point, halfSize, face);
	return vec2(silhouetteCoverage(point, halfSize), proceduralBackHint(point, halfSize));
}

vec2 holeInk(vec2 point, vec2 halfSize) {
	if (uHasHole > 0.5) {
		vec2 cardUv = clamp(
			vec2(0.5 + point.x / (2.0 * halfSize.x), 0.5 - point.y / (2.0 * halfSize.y)),
			0.005,
			0.995
		);
		return texelInk(texture(uHole, cardUv));
	}
	if (uHasCardBack > 0.5) {
		vec2 cardUv = clamp(
			vec2(0.5 + point.x / (2.0 * halfSize.x), 0.5 - point.y / (2.0 * halfSize.y)),
			0.005,
			0.995
		);
		vec2 ink = texelInk(texture(uCardBack, cardUv));
		return vec2(silhouetteCoverage(point, halfSize), ink.y);
	}
	return vec2(silhouetteCoverage(point, halfSize), proceduralHoleHint(point, halfSize));
}

/** Distance to the level set of the wavy ellipse, in device pixels. */
float fieldLineShare(vec2 pixel) {
	float share = 0.0;
	for (int index = 0; index < FIELD_LINE_COUNT; index++) {
		vec4 orbit = uOrbits[index];
		vec2 radii = max(orbit.zw, vec2(1.0));
		vec2 q = (pixel - orbit.xy) / radii;
		float angle = atan(q.y, q.x);
		float wave = FIELD_WAVE_AMPLITUDE * sin(angle * FIELD_WAVE_LOBES + uFieldPhase + float(index));
		vec2 warped = q / (1.0 + wave);
		float level = dot(warped, warped) - 1.0;
		vec2 gradient = (2.0 * warped) / radii;
		float gap = abs(level) / max(length(gradient), 0.0001);
		share = max(share, (1.0 - step(FIELD_LINE_WIDTH, gap)) * uFieldLineShare);
	}
	return share;
}

/** 1 at the hole core, 0 at the glow radius, monotonic in between. */
float holeGlowT(vec2 pixel) {
	float distanceToHole = length(pixel - uHoleCenter);
	float core = uHoleHalfSize.y * GLOW_CORE_SHARE;
	float radius = max(uHoleGlowRadius, core + 1.0);
	return clamp(1.0 - (distanceToHole - core) / (radius - core), 0.0, 1.0);
}

void main() {
	vec2 pixel = gl_FragCoord.xy;
	float solidCovered = 0.0;
	float solidHint = 0.0;
	float opaqueCovered = 0.0;
	float trailShare = 0.0;

	for (int index = 0; index < CARD_COUNT; index++) {
		vec4 pose = uCards[index];
		vec4 motion = uCardMotion[index];
		vec4 cardSize = uCardSize[index];
		vec2 halfSize = cardSize.xy;
		int face = int(cardSize.z + 0.5);
		float edgeHalfWidth = max(cardSize.w, 1.0);

		vec2 delta = pixel - pose.xy;
		vec2 local = vec2(
			pose.z * delta.x + pose.w * delta.y,
			-pose.w * delta.x + pose.z * delta.y
		);

		float flip = motion.w;
		float flipAbs = abs(flip);
		float projectedHalfWidth = flipAbs * halfSize.x;
		// INFO: the slab has thickness; never let the width collapse to zero.
		float solidHalfWidth = max(projectedHalfWidth, edgeHalfWidth);
		float solidScale = solidHalfWidth / halfSize.x;

		vec2 point = vec2(local.x / solidScale, local.y);
		float corner = min(halfSize.x, halfSize.y) * CORNER_SHARE;
		float boxDistance = roundedBox(point, halfSize, corner);

#if TRAIL_ENABLED
		vec4 farTrail = uTrail[(SMEAR_SAMPLES - 1) * CARD_COUNT + index];
		float trailSpan = min(length(pose.xy - farTrail.xy), uTrailLimit);
		float reach = trailSpan / solidScale + 2.0;
		if (boxDistance > reach) continue;
#else
		if (boxDistance > 0.0) continue;
#endif

		if (boxDistance <= 0.0) {
			if (projectedHalfWidth <= edgeHalfWidth) {
				// INFO: edge-on slab: no atlas sampling, solid hint + base rim.
				float edgeCorner = min(edgeHalfWidth, halfSize.y) * CORNER_SHARE;
				float edgeDistance = roundedBox(local, vec2(edgeHalfWidth, halfSize.y), edgeCorner);
				float edgeRim = edgeHalfWidth * EDGE_OUTLINE_SHARE;
				float rim = 1.0 - step(-edgeRim, edgeDistance);
				solidHint = 1.0 - rim;
				solidCovered = step(edgeDistance, 0.0);
			} else {
				vec2 ink = cardInk(point, halfSize, face, flip);
				solidHint = ink.y;
				solidCovered = ink.x;
			}
			opaqueCovered = max(opaqueCovered, solidCovered);
		}

#if TRAIL_ENABLED
		// INFO: the ghost only exists outside card rectangles.
		if (boxDistance > 0.0) {
			for (int lag = 1; lag <= SMEAR_SAMPLES; lag++) {
				// INFO: the solid ghost uses fewer frames so it reads as motion.
				if (!TRAIL_DITHER && lag > 2) break;
				vec4 trailPose = uTrail[(lag - 1) * CARD_COUNT + index];
				if (length(pose.xy - trailPose.xy) > uTrailLimit) continue;
				vec2 trailDelta = pixel - trailPose.xy;
				vec2 trailLocal = vec2(
					trailPose.z * trailDelta.x + trailPose.w * trailDelta.y,
					-trailPose.w * trailDelta.x + trailPose.z * trailDelta.y
				);
				float trailScale = max(flipAbs, TRAIL_MIN_FLIP);
				vec2 trailPoint = vec2(trailLocal.x / trailScale, trailLocal.y);
				float trailDistance = roundedBox(trailPoint, halfSize, corner);
				float weight = 1.0 - float(lag) / float(SMEAR_SAMPLES + 1);
				float ghost;
				if (TRAIL_DITHER) {
					vec2 ink = cardInk(trailPoint, halfSize, face, flip);
					ghost = step(trailDistance, 0.0) * ink.x;
				} else {
					float rim = min(halfSize.x, halfSize.y) * TRAIL_RIM_SHARE;
					ghost = step(trailDistance, 0.0) * (1.0 - step(trailDistance, -rim));
				}
				trailShare = max(trailShare, ghost * weight);
			}
		}
#endif
	}

	// INFO: the focal card is drawn last, on top of the flow.
	vec2 holeDelta = pixel - uHoleCenter;
	vec2 holeLocal = vec2(
		uHoleRotation.x * holeDelta.x + uHoleRotation.y * holeDelta.y,
		-uHoleRotation.y * holeDelta.x + uHoleRotation.x * holeDelta.y
	);
	if (abs(holeLocal.x) <= uHoleHalfSize.x && abs(holeLocal.y) <= uHoleHalfSize.y) {
		vec2 ink = holeInk(holeLocal, uHoleHalfSize);
		solidHint = ink.y;
		solidCovered = ink.x;
		opaqueCovered = max(opaqueCovered, ink.x);
	}

	float threshold = bayer4(floor(pixel * DITHER_SCALE)) + 0.0001;
	float field = fieldLineShare(pixel) * (1.0 - opaqueCovered) * (1.0 - uShade);
	float lineHint = step(threshold, field);
	float glowT = holeGlowT(pixel) * (1.0 - opaqueCovered);
	float strength = uHoleGlowStrength * (1.0 - 0.35 * uShade);
	float midShare = glowT * GLOW_MID_SHARE * strength;
	float hintShare = smoothstep(0.55, 1.0, glowT) * GLOW_HINT_SHARE * strength;
	float glowLevel = midShare + hintShare;
	float midLit = step(threshold, min(glowLevel, 0.999));
	float hintLit = step(threshold, max(glowLevel - 1.0, 0.0));

	vec3 colour = uBase;
	if (midLit > 0.5) colour = uMid;
	if (hintLit > 0.5) colour = uHint;
	if (lineHint > 0.5) colour = uHint;
#if TRAIL_ENABLED
	float trail = clamp(trailShare * (1.0 - uShade) * (1.0 - opaqueCovered), 0.0, 0.8);
	float trailCoverage = trailShare * (1.0 - opaqueCovered);
	float trailHint = TRAIL_DITHER ? step(threshold, trail) : step(0.5, trailCoverage);
	if (trailHint > 0.5) colour = uHint;
#endif
	if (solidCovered > 0.5) colour = mix(uBase, uHint, solidHint);

	fragColor = vec4(colour, 1.0);
}
`;
