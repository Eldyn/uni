/**
 * @file backdrop.glsl.ts
 * @brief Fragment source for the Shop and My Collection backdrop, kept as a
 * string because GLSL has no module system and the component compiles it
 * directly.
 */

import bayerDither from "$lib/shaders/chunks/bayerDither.glsl?raw";
import { BACKDROP_CARD_COUNT, BACKDROP_TRAIL_SAMPLES } from "$lib/shop/backdropCards";

/**
 * "Card field": a handful of cards sweep large arcs around slowly drifting
 * magnetic poles. The pose uniforms are computed once per frame on the CPU
 * (see backdropCards.ts), so no trigonometry runs per pixel.
 *
 * The card is solid two-tone. The atlas and back are already painted in the
 * two home colours, so a texel is hint when its colour is measurably away
 * from uBase and it is opaque; everything else is base. PALETTE_EPSILON sits
 * between black (about 0.17 from base) and the hint blue (about 0.24), so the
 * blue body stays hint while black glyphs and outlines stay base. A grayscale
 * or white fallback face still maps by the same distance and alpha rule.
 * There is no Bayer stipple inside the card, its glyphs or its weave.
 *
 * Only the trailing ghost is dithered. uTrail holds the same pose function
 * evaluated one to four frames back; each covered sample contributes a
 * weight to a trail share, and the shared Bayer matrix turns that share into
 * a pixel-art fade. A solid card always covers a trail.
 *
 * A slab has thickness. The solid half-width is clamped to uCardSize.w, so a
 * card never collapses to nothing at 90 degrees. Within that edge band the
 * card draws a screen-space slab: a solid hint body with a base rim, no atlas
 * sampling. The front/back swap therefore happens while the thin edge is on
 * screen, not while the card is invisible. Trails keep the old silhouette and
 * may fade through edge-on via their dither.
 *
 * Faces come from one committed atlas: 86x120 cells in one row. The cell
 * count comes from the image dimensions and is passed as uFaceCount, so owner
 * artwork with more values just works; a face with no bit in uFaceMask falls
 * back to a plain solid field.
 *
 * The flip is a horizontal scale, not a second texture: uCardMotion.w is the
 * signed cosine of the flip phase. A negative value shows the back sprite,
 * a positive value shows the face atlas.
 *
 * Dim: uShade applies to the trail share only. Solid card values stay fully
 * legible at dim 0.45; the ghost fades instead.
 *
 * WebGL2 / GLSL ES 3.00.
 */
export const BACKDROP_FRAGMENT_SOURCE = `#version 300 es
precision highp float;

const int CARD_COUNT = ${BACKDROP_CARD_COUNT};
const int SMEAR_SAMPLES = ${BACKDROP_TRAIL_SAMPLES};

uniform vec3 uBase;
uniform vec3 uHint;
uniform float uShade;
uniform sampler2D uCardBack;
uniform float uHasCardBack;
uniform sampler2D uCardFaces;
uniform int uFaceCount;
uniform int uFaceMask;
uniform vec4 uCards[CARD_COUNT];
uniform vec4 uCardMotion[CARD_COUNT];
uniform vec4 uCardSize[CARD_COUNT];
uniform vec4 uTrail[SMEAR_SAMPLES * CARD_COUNT];
uniform float uTrailLimit;

out vec4 fragColor;

const float PALETTE_EPSILON = 0.2;
const float MAX_TRAIL_SHARE = 0.8;
const float DITHER_SCALE = 0.5;
const float CORNER_SHARE = 0.12;
const float BORDER_SHARE = 0.045;
const float EDGE_OUTLINE_SHARE = 0.34;
const float TRAIL_MIN_FLIP = 0.02;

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

/** A texel is hint when it is opaque and measurably away from uBase. */
float paletteHint(vec4 texel) {
	return step(PALETTE_EPSILON, length(texel.rgb - uBase)) * step(0.5, texel.a);
}

bool faceReady(int face) {
	return ((uFaceMask >> face) & 1) == 1;
}

float cardFacesHint(vec2 point, vec2 halfSize, int face) {
	vec2 cardUv = vec2(0.5 + point.x / (2.0 * halfSize.x), 0.5 - point.y / (2.0 * halfSize.y));
	float faceCount = float(max(uFaceCount, 1));
	float atlasX = (float(face) + clamp(cardUv.x, 0.005, 0.995)) / faceCount;
	vec4 texel = texture(uCardFaces, vec2(atlasX, clamp(cardUv.y, 0.005, 0.995)));
	return paletteHint(texel);
}

float cardBackHint(vec2 point, vec2 halfSize) {
	vec2 cardUv = vec2(0.5 + point.x / (2.0 * halfSize.x), 0.5 - point.y / (2.0 * halfSize.y));
	vec4 texel = texture(uCardBack, clamp(cardUv, 0.005, 0.995));
	return paletteHint(texel);
}

float cardHint(vec2 point, vec2 halfSize, int face, float flip) {
	if (flip >= 0.0) {
		if (faceReady(face)) return cardFacesHint(point, halfSize, face);
		return 1.0;
	}
	if (uHasCardBack > 0.5) return cardBackHint(point, halfSize);
	return proceduralBackHint(point, halfSize);
}

void main() {
	vec2 pixel = gl_FragCoord.xy;
	float solidCovered = 0.0;
	float solidHint = 0.0;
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
			if (projectedHalfWidth <= edgeHalfWidth) {
				// INFO: edge-on slab: no atlas sampling, solid hint + base rim.
				float edgeCorner = min(edgeHalfWidth, halfSize.y) * CORNER_SHARE;
				float edgeDistance = roundedBox(local, vec2(edgeHalfWidth, halfSize.y), edgeCorner);
				float edgeRim = edgeHalfWidth * EDGE_OUTLINE_SHARE;
				solidHint = step(edgeDistance, 0.0) * (1.0 - step(-edgeRim, edgeDistance));
			} else {
				float hint = cardHint(point, halfSize, face, flip);
				float borderWidth = min(halfSize.x, halfSize.y) * BORDER_SHARE;
				float border = step(0.0, flip) * step(-borderWidth, boxDistance);
				solidHint = hint * (1.0 - border);
			}
			solidCovered = 1.0;
		}

		// INFO: only pixels near the silhouette need the trailing samples.
		if (boxDistance > -reach) {
			for (int lag = 1; lag <= SMEAR_SAMPLES; lag++) {
				vec4 trailPose = uTrail[(lag - 1) * CARD_COUNT + index];
				// INFO: a trail sample across a torus wrap is not a real ghost.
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
				float covered = step(trailDistance, 0.0) * weight;
				if (covered > 0.0) {
					trailShare = max(trailShare, covered * cardHint(trailPoint, halfSize, face, flip));
				}
			}
		}
	}

	// INFO: the card is solid; only the trailing ghost is dithered.
	float threshold = bayer4(floor(pixel * DITHER_SCALE)) + 0.0001;
	float trail = clamp(trailShare * (1.0 - uShade), 0.0, MAX_TRAIL_SHARE);
	float ditherHint = step(threshold, trail);
	float hint = solidCovered > 0.5 ? solidHint : ditherHint;
	fragColor = vec4(mix(uBase, uHint, hint), 1.0);
}
`;
