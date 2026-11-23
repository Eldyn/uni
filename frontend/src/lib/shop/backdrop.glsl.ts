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
	BACKDROP_TRAIL_SAMPLES
} from "$lib/shop/backdropCards";

/**
 * Ship the card silhouette as the painted art, not the full atlas cell.
 * `false` keeps the trail a solid silhouette outline (two card-shaped
 * echoes); `true` restores the filled ordered-dither ghost for comparison.
 */
export const BACKDROP_TRAIL_DITHER = false;

/** Dither share for the orbit field lines and the hole halo. */
export const BACKDROP_FIELD_LINE_SHARE = 0.32;

/**
 * "Card field": cards sweep large arcs around slowly drifting magnetic poles,
 * with thin field lines, a black-hole focal card and a pulsed dither halo.
 *
 * The card is solid two-tone. The face body is cropped out of the atlas cell
 * (uFaceUvRect) so the silhouette is the painted art, and the sprite alpha is
 * the coverage: transparent margins, corner notches and glyph holes are not
 * part of the card. The trail is drawn only outside every card rectangle, so
 * no ghost is trapped in a transparent margin. The palette is resolved by
 * colour distance from uBase, so the owner's painted blue is hint and its
 * black is base; a grayscale fallback still maps by the same rule.
 *
 * The trail is a solid silhouette outline by default: two card-shaped
 * echoes behind the card. BACKDROP_TRAIL_DITHER switches it back to the
 * filled Bayer ghost; both are two colours with alpha 1.
 *
 * A slab has thickness. The solid half-width is clamped to uCardSize.w so a
 * card never collapses at 90 degrees; within that band the card draws a
 * screen-space slab with a solid hint body and a base rim, no atlas sampling.
 *
 * Thin field lines follow each card's orbit ellipse. They are one-pixel
 * dithered hint arcs and are drawn only in the gaps between card rectangles.
 * The focal card sits at a fixed anchor, rotates slowly in plane and carries
 * a ring halo whose radius/share step through eight quantized phases.
 *
 * WebGL2 / GLSL ES 3.00.
 */
export const BACKDROP_FRAGMENT_SOURCE = `#version 300 es
precision highp float;

const int CARD_COUNT = ${BACKDROP_CARD_COUNT};
const int FIELD_LINE_COUNT = ${BACKDROP_POLE_COUNT};
const int SMEAR_SAMPLES = ${BACKDROP_TRAIL_SAMPLES};
const int SOLID_TRAIL_SAMPLES = 2;
const bool TRAIL_DITHER = ${BACKDROP_TRAIL_DITHER ? "true" : "false"};

uniform vec3 uBase;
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
uniform vec4 uTrail[SMEAR_SAMPLES * CARD_COUNT];
uniform float uTrailLimit;
uniform vec4 uOrbits[FIELD_LINE_COUNT];
uniform float uFieldLineShare;
uniform vec2 uHoleCenter;
uniform vec2 uHoleHalfSize;
uniform vec2 uHoleRotation;
uniform float uHoleGlowRadius;
uniform float uHoleGlowShare;

out vec4 fragColor;

const float PALETTE_EPSILON = 0.2;
const float MAX_TRAIL_SHARE = 0.8;
const float DITHER_SCALE = 0.5;
const float CORNER_SHARE = 0.12;
const float EDGE_OUTLINE_SHARE = 0.34;
const float TRAIL_MIN_FLIP = 0.02;
const float TRAIL_RIM_SHARE = 0.07;
const float FIELD_LINE_WIDTH = 0.7;
const float HALO_WIDTH = 2.0;
const float HALO_OUTER_SCALE = 1.28;
const float HALO_OUTER_SHARE = 0.55;

${bayerDither}

float roundedBox(vec2 point, vec2 halfSize, float corner) {
	vec2 outside = abs(point) - halfSize + corner;
	return length(max(outside, 0.0)) + min(max(outside.x, outside.y), 0.0) - corner;
}

float proceduralHoleHint(vec2 point, vec2 halfSize) {
	vec2 q = point / halfSize;
	float radius = length(q);
	float core = step(radius, 0.34);
	float rim = step(0.58, radius) * step(radius, 0.72);
	return 1.0 - max(core, rim);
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

vec2 backInk(vec2 point, vec2 halfSize) {
	vec2 cardUv = clamp(
		vec2(0.5 + point.x / (2.0 * halfSize.x), 0.5 - point.y / (2.0 * halfSize.y)),
		0.005,
		0.995
	);
	return texelInk(texture(uCardBack, cardUv));
}

vec2 cardInk(vec2 point, vec2 halfSize, int face, float flip) {
	if (flip >= 0.0) {
		if (faceReady(face)) return faceInk(point, halfSize, face);
		return vec2(1.0, 1.0);
	}
	if (uHasCardBack > 0.5) return backInk(point, halfSize);
	return vec2(1.0, proceduralBackHint(point, halfSize));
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
	if (uHasCardBack > 0.5) return backInk(point, halfSize);
	return vec2(1.0, proceduralHoleHint(point, halfSize));
}

/**
 * Distance to the level set of the ellipse, in device pixels, so the field
 * line stays thin wherever it runs.
 */
float fieldLineShare(vec2 pixel) {
	float share = 0.0;
	for (int index = 0; index < FIELD_LINE_COUNT; index++) {
		vec4 orbit = uOrbits[index];
		vec2 radii = max(orbit.zw, vec2(1.0));
		vec2 q = (pixel - orbit.xy) / radii;
		float level = dot(q, q) - 1.0;
		vec2 gradient = (2.0 * q) / radii;
		float gap = abs(level) / max(length(gradient), 0.0001);
		share = max(share, (1.0 - step(FIELD_LINE_WIDTH, gap)) * uFieldLineShare);
	}
	return share;
}

float holeHaloShare(vec2 pixel) {
	float radius = length(pixel - uHoleCenter);
	float ring = 1.0 - step(HALO_WIDTH, abs(radius - uHoleGlowRadius));
	float outer = 1.0 - step(
		HALO_WIDTH,
		abs(radius - uHoleGlowRadius * HALO_OUTER_SCALE)
	);
	return max(ring * uHoleGlowShare, outer * uHoleGlowShare * HALO_OUTER_SHARE);
}

void main() {
	vec2 pixel = gl_FragCoord.xy;
	float solidCovered = 0.0;
	float solidHint = 0.0;
	float rectCovered = 0.0;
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

		vec4 farTrail = uTrail[(SMEAR_SAMPLES - 1) * CARD_COUNT + index];
		float trailSpan = min(length(pose.xy - farTrail.xy), uTrailLimit);
		float reach = trailSpan / solidScale + 2.0;
		if (boxDistance > reach) continue;

		if (boxDistance <= 0.0) {
			rectCovered = 1.0;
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
		}

		// INFO: the ghost only exists outside card rectangles.
		if (boxDistance > 0.0) {
			for (int lag = 1; lag <= SMEAR_SAMPLES; lag++) {
				// INFO: the solid ghost uses fewer frames so it reads as motion.
				if (!TRAIL_DITHER && lag > SOLID_TRAIL_SAMPLES) break;
				vec4 trailPose = uTrail[(lag - 1) * CARD_COUNT + index];
				if (length(pose.xy - trailPose.xy) > uTrailLimit) continue;
				vec2 trailDelta = pixel - trailPose.xy;
				vec2 trailLocal = vec2(
					trailPose.z * trailDelta.x + trailPose.w * trailDelta.y,
					-trailPose.w * trailDelta.x + trailPose.z * trailDelta.y
				);
				float trailScale = max(flipAbs, TRAIL_MIN_FLIP);
				vec2 trailPoint = vec2(trailLocal.x / trailScale, trailLocal.y);
				// INFO: the ghost needs its own silhouette; without this the
				// clamped sprite edge alpha would stretch into an endless bar.
				float trailDistance = roundedBox(trailPoint, halfSize, corner);
				float weight = 1.0 - float(lag) / float(SMEAR_SAMPLES + 1);
				float ghost;
				if (TRAIL_DITHER) {
					vec2 ink = cardInk(trailPoint, halfSize, face, flip);
					ghost = step(trailDistance, 0.0) * ink.x;
				} else {
					// INFO: a thin outline reads as motion without merging
					// into the solid card or turning into a filled blob.
					float rim = min(halfSize.x, halfSize.y) * TRAIL_RIM_SHARE;
					ghost = step(trailDistance, 0.0) * (1.0 - step(trailDistance, -rim));
				}
				trailShare = max(trailShare, ghost * weight);
			}
		}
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
		rectCovered = 1.0;
	}

	float lineShare = max(fieldLineShare(pixel), holeHaloShare(pixel)) * (1.0 - rectCovered);
	float threshold = bayer4(floor(pixel * DITHER_SCALE)) + 0.0001;
	float trailCoverage = trailShare * (1.0 - rectCovered);
	float trail = clamp(trailCoverage * (1.0 - uShade), 0.0, MAX_TRAIL_SHARE);
	// INFO: the solid ghost stays visible at any dim; only the dither fades.
	float trailHint = TRAIL_DITHER ? step(threshold, trail) : step(0.5, trailCoverage);
	float lineHint = step(threshold, lineShare);
	float hint = solidCovered > 0.5 ? solidHint : max(trailHint, lineHint);
	fragColor = vec4(mix(uBase, uHint, hint), 1.0);
}
`;
