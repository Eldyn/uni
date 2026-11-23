/**
 * @file backdrop.glsl.ts
 * @brief Fragment source for the Shop and My Collection backdrop, kept as a
 * string because GLSL has no module system and the component compiles it
 * directly.
 */

import bayerDither from "$lib/shaders/chunks/bayerDither.glsl?raw";
import { BACKDROP_CARD_COUNT } from "$lib/shop/backdropCards";
import { BACKDROP_FACE_COUNT } from "$lib/shop/cardFaceAtlas";
import { BACKDROP_MAX_FPS } from "$lib/shop/backdropTiming";

/** One animation step, in seconds. The smear trail uses the same step. */
const FRAME_SECONDS = (1 / BACKDROP_MAX_FPS).toFixed(5);

/**
 * "Card flow": several cards travel straight-ish lanes across the pane, each
 * with its own slow lateral sway, gentle orientation wobble and independent
 * front/back flip. The pose uniforms are computed once per frame on the CPU
 * (see backdropCards.ts), so no trigonometry runs per pixel.
 *
 * Two colours, no blending. The void is always uBase and never dithers.
 * A card face adds uHint through the home 4x4 Bayer matrix on 2x2
 * device-pixel cells, so every canvas pixel is exactly one of the two
 * palette colours and alpha is always 1.
 *
 * Faces come from one committed atlas: ten 86x120 grayscale+alpha cells in a
 * row (BACKDROP_FACE_ATLAS), sampled with the card's deterministic face
 * value and a small inset so NEAREST never bleeds between cells. Luminance
 * and alpha choose the hint share, so a white card body dithers densely and
 * the transparent digit holes stay base. If the atlas fails or has zero
 * size, the ten base-deck files are composed into the same row at runtime. A
 * face with no bit in uFaceMask falls back to the plain face field.
 *
 * The back is one texture, mapped with a steeper luminance ramp than the
 * faces: the sprite's own dark outline stays base, the two mid greys become
 * clearly different dither shares and the bright border is the densest. A
 * failed back URL draws the procedural back below instead.
 *
 * The flip is a horizontal scale, not a second texture: uCardMotion.w is the
 * signed cosine of the flip phase. A negative value shows the back sprite,
 * a positive value shows the face atlas. The card dither-fades out as it
 * turns edge-on, so a 1px line never pops into view.
 *
 * Dim: uShade multiplies the whole card field, so a higher dim means a
 * sparser hint dither and fainter cards; it never touches the void. The
 * share is clamped to MAX_HINT_SHARE (10 of 16 Bayer cells), the same
 * contract as the old lattice, so backdrop text keeps its contrast. The
 * bright end of every ramp is deliberately high so digits and the weave stay
 * legible at dim 0.45.
 *
 * Smear: the trailing edge samples the card silhouette one and two frames
 * back along the card's own velocity, analytically, and takes the strongest
 * weighted sample. It is a temporal trail, not alpha blending, so it stays
 * inside the two-colour rule.
 *
 * WebGL2 / GLSL ES 3.00.
 */
export const BACKDROP_FRAGMENT_SOURCE = `#version 300 es
precision highp float;

const int CARD_COUNT = ${BACKDROP_CARD_COUNT};
const int FACE_COUNT = ${BACKDROP_FACE_COUNT};
const float FRAME_S = ${FRAME_SECONDS};
const int SMEAR_SAMPLES = 2;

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

out vec4 fragColor;

const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);
const float FACE_LIGHT = 0.62;
const float FACE_DARK_LIGHT = 0.2;
const float FACE_BRIGHT_LIGHT = 1.0;
const float FACE_LUMA_CUT = 0.2;
const float FACE_LUMA_FLOOR = 0.22;
const float FACE_LUMA_CEIL = 0.6;
const float BACK_DARK_LIGHT = 0.5;
const float BACK_LIGHT_LIGHT = 1.0;
const float BACK_LUMA_CUT = 0.14;
const float BACK_LUMA_FLOOR = 0.3;
const float BACK_LUMA_CEIL = 0.55;
const float MAX_HINT_SHARE = 0.625;
const float DITHER_SCALE = 0.5;
const float CORNER_SHARE = 0.12;
const float BORDER_SHARE = 0.045;
const float MIN_FLIP = 0.02;

${bayerDither}

float roundedBox(vec2 point, vec2 halfSize, float corner) {
	vec2 outside = abs(point) - halfSize + corner;
	return length(max(outside, 0.0)) + min(max(outside.x, outside.y), 0.0) - corner;
}

float proceduralBack(vec2 point, vec2 halfSize) {
	float edge = max(abs(point.x) / halfSize.x, abs(point.y) / halfSize.y);
	float rim = 1.0 - edge;
	float outline = step(rim, 0.05);
	float frame = step(rim, 0.12) * (1.0 - outline);
	vec2 weave = abs(fract(point / (halfSize * 0.55)) - 0.5);
	float motif = step(0.3, max(weave.x, weave.y)) * 0.42;
	return frame * FACE_LIGHT + motif * (1.0 - outline) * (1.0 - frame);
}

bool faceReady(int face) {
	return ((uFaceMask >> face) & 1) == 1;
}

float cardFacesLight(vec2 point, vec2 halfSize, int face) {
	vec2 cardUv = vec2(0.5 + point.x / (2.0 * halfSize.x), 0.5 - point.y / (2.0 * halfSize.y));
	float atlasX = (float(face) + clamp(cardUv.x, 0.005, 0.995)) / float(FACE_COUNT);
	vec4 texel = texture(uCardFaces, vec2(atlasX, clamp(cardUv.y, 0.005, 0.995)));
	float luma = dot(texel.rgb, LUMA);
	float shape = step(0.5, texel.a) * step(FACE_LUMA_CUT, luma);
	float level = smoothstep(FACE_LUMA_FLOOR, FACE_LUMA_CEIL, luma);
	return mix(FACE_DARK_LIGHT, FACE_BRIGHT_LIGHT, level) * shape;
}

float cardBackLight(vec2 point, vec2 halfSize) {
	vec2 cardUv = vec2(0.5 + point.x / (2.0 * halfSize.x), 0.5 - point.y / (2.0 * halfSize.y));
	vec4 texel = texture(uCardBack, clamp(cardUv, 0.005, 0.995));
	float luma = dot(texel.rgb, LUMA);
	float shape = step(BACK_LUMA_CUT, luma) * step(0.5, texel.a);
	float level = smoothstep(BACK_LUMA_FLOOR, BACK_LUMA_CEIL, luma);
	return mix(BACK_DARK_LIGHT, BACK_LIGHT_LIGHT, level) * shape;
}

float cardFaceLight(vec2 point, vec2 halfSize, int face, float flip) {
	if (flip >= 0.0) {
		if (faceReady(face)) return cardFacesLight(point, halfSize, face);
		return FACE_LIGHT;
	}
	if (uHasCardBack > 0.5) return cardBackLight(point, halfSize);
	return proceduralBack(point, halfSize);
}

void main() {
	vec2 pixel = gl_FragCoord.xy;
	float light = 0.0;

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
		vec2 velocityLocal = vec2(
			pose.z * motion.x + pose.w * motion.y,
			-pose.w * motion.x + pose.z * motion.y
		);

		// INFO: the flip narrows the card horizontally; MIN_FLIP keeps the
		// edge-on frame a thin line instead of a divide by zero.
		float flip = motion.w;
		float flipAbs = max(abs(flip), MIN_FLIP);
		vec2 point = vec2(local.x / flipAbs, local.y);
		float corner = min(halfSize.x, halfSize.y) * CORNER_SHARE;
		float boxDistance = roundedBox(point, halfSize, corner);
		float reach = length(velocityLocal) * (float(SMEAR_SAMPLES) * FRAME_S) / flipAbs + 2.0;
		if (boxDistance > reach) continue;

		float lit = 0.0;
		if (boxDistance <= 0.0) {
			float faceLight = cardFaceLight(point, halfSize, face, flip);
			float borderWidth = min(halfSize.x, halfSize.y) * BORDER_SHARE;
			float border = step(0.0, flip) * step(-borderWidth, boxDistance);
			lit = faceLight * (1.0 - border);
		}

		// INFO: only pixels near the silhouette need the trailing samples.
		if (boxDistance > -reach) {
			for (int lag = 1; lag <= SMEAR_SAMPLES; lag++) {
				float age = float(lag) * FRAME_S;
				vec2 slide = local + velocityLocal * age;
				float turn = motion.z * age;
				vec2 turned = vec2(slide.x - turn * slide.y, slide.y + turn * slide.x);
				vec2 trailPoint = vec2(turned.x / flipAbs, turned.y);
				float trailDistance = roundedBox(trailPoint, halfSize, corner);
				float weight = 1.0 - float(lag) / float(SMEAR_SAMPLES + 1);
				float trail = step(trailDistance, 0.0) * weight;
				if (trail > 0.0) {
					lit = max(lit, trail * cardFaceLight(trailPoint, halfSize, face, flip));
				}
			}
		}

		light = max(light, lit * smoothstep(0.22, 0.42, abs(flip)));
	}

	// INFO: the void stays base because its light is 0; dim only scales the
	// card field, never the field's own colour.
	float share = clamp(light * (1.0 - uShade), 0.0, MAX_HINT_SHARE);
	float threshold = bayer4(floor(pixel * DITHER_SCALE)) + 0.0001;
	fragColor = vec4(mix(uBase, uHint, step(threshold, share)), 1.0);
}
`;
