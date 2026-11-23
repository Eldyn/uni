/**
 * @file backdrop.glsl.ts
 * @brief Fragment source for the Shop and My Collection backdrop, kept as a
 * string because GLSL has no module system and the component compiles it
 * directly.
 */

import bayerDither from "$lib/shaders/chunks/bayerDither.glsl?raw";
import { BACKDROP_CARD_COUNT, BACKDROP_TRAIL_SAMPLES } from "$lib/shop/backdropCards";
import { BACKDROP_FACE_COUNT } from "$lib/shop/cardFaceAtlas";

/**
 * "Card field": a handful of cards sweep large arcs around slowly drifting
 * magnetic poles. The pose uniforms are computed once per frame on the CPU
 * (see backdropCards.ts), so no trigonometry runs per pixel.
 *
 * The card itself is solid two-tone. Every sprite texel is a hard yes/no:
 * alpha and luminance above the cut are hint, everything else is base. There
 * is no Bayer stipple inside the card, its digits or its weave. The front
 * border ring and the back outline are base by construction.
 *
 * Only the trailing ghost is dithered. uTrail holds the same pose function
 * evaluated one to four frames back; each covered sample contributes a
 * weight to a trail share, and the shared Bayer matrix turns that share into
 * a pixel-art fade. A solid card always covers a trail, so the trail never
 * bleeds through the card.
 *
 * Faces come from one committed atlas: ten 86x120 grayscale+alpha cells in a
 * row (BACKDROP_FACE_ATLAS), sampled with the card's deterministic face
 * value and an inset so NEAREST never bleeds between cells. If the atlas
 * fails or has zero size, the ten base-deck files are composed into the same
 * row at runtime. A face with no bit in uFaceMask falls back to a plain
 * solid field.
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
const int FACE_COUNT = ${BACKDROP_FACE_COUNT};
const int SMEAR_SAMPLES = ${BACKDROP_TRAIL_SAMPLES};

uniform vec3 uBase;
uniform vec3 uHint;
uniform float uShade;
uniform sampler2D uCardBack;
uniform float uHasCardBack;
uniform sampler2D uCardFaces;
uniform int uFaceMask;
uniform vec4 uCards[CARD_COUNT];
uniform vec4 uCardMotion[CARD_COUNT];
uniform vec4 uCardSize[CARD_COUNT];
uniform vec4 uTrail[SMEAR_SAMPLES * CARD_COUNT];
uniform float uTrailLimit;

out vec4 fragColor;

const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);
const float FACE_SOLID_CUT = 0.5;
const float BACK_SOLID_CUT = 0.45;
const float MAX_TRAIL_SHARE = 0.8;
const float DITHER_SCALE = 0.5;
const float CORNER_SHARE = 0.12;
const float BORDER_SHARE = 0.045;
const float MIN_FLIP = 0.02;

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

bool faceReady(int face) {
	return ((uFaceMask >> face) & 1) == 1;
}

float cardFacesHint(vec2 point, vec2 halfSize, int face) {
	vec2 cardUv = vec2(0.5 + point.x / (2.0 * halfSize.x), 0.5 - point.y / (2.0 * halfSize.y));
	float atlasX = (float(face) + clamp(cardUv.x, 0.005, 0.995)) / float(FACE_COUNT);
	vec4 texel = texture(uCardFaces, vec2(atlasX, clamp(cardUv.y, 0.005, 0.995)));
	return step(0.5, texel.a) * step(FACE_SOLID_CUT, dot(texel.rgb, LUMA));
}

float cardBackHint(vec2 point, vec2 halfSize) {
	vec2 cardUv = vec2(0.5 + point.x / (2.0 * halfSize.x), 0.5 - point.y / (2.0 * halfSize.y));
	vec4 texel = texture(uCardBack, clamp(cardUv, 0.005, 0.995));
	return step(0.5, texel.a) * step(BACK_SOLID_CUT, dot(texel.rgb, LUMA));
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

		vec2 delta = pixel - pose.xy;
		vec2 local = vec2(
			pose.z * delta.x + pose.w * delta.y,
			-pose.w * delta.x + pose.z * delta.y
		);

		// INFO: the flip narrows the card horizontally; MIN_FLIP keeps the
		// edge-on frame a thin line instead of a divide by zero.
		float flip = motion.w;
		float flipAbs = max(abs(flip), MIN_FLIP);
		vec2 point = vec2(local.x / flipAbs, local.y);
		float corner = min(halfSize.x, halfSize.y) * CORNER_SHARE;
		float boxDistance = roundedBox(point, halfSize, corner);

		vec4 farTrail = uTrail[(SMEAR_SAMPLES - 1) * CARD_COUNT + index];
		float trailSpan = min(length(pose.xy - farTrail.xy), uTrailLimit);
		float reach = trailSpan / flipAbs + 2.0;
		if (boxDistance > reach) continue;

		if (boxDistance <= 0.0) {
			float hint = cardHint(point, halfSize, face, flip);
			float borderWidth = min(halfSize.x, halfSize.y) * BORDER_SHARE;
			float border = step(0.0, flip) * step(-borderWidth, boxDistance);
			solidHint = hint * (1.0 - border);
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
				vec2 trailPoint = vec2(trailLocal.x / flipAbs, trailLocal.y);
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
