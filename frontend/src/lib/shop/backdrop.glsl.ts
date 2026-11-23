/**
 * @file backdrop.glsl.ts
 * @brief Fragment source for the Shop and My Collection backdrop, kept as a
 * string because GLSL has no module system and the component compiles it
 * directly.
 */

import bayerDither from "$lib/shaders/chunks/bayerDither.glsl?raw";
import { BACKDROP_CARD_COUNT } from "$lib/shop/backdropCards";
import { BACKDROP_MAX_FPS } from "$lib/shop/backdropTiming";

/** One animation step, in seconds. The smear trail uses the same step. */
const FRAME_SECONDS = (1 / BACKDROP_MAX_FPS).toFixed(5);

/**
 * "Card stream": several cards drift across the pane, each with its own
 * velocity, spin and front/back flip. The pose uniforms are computed once
 * per frame on the CPU (see backdropCards.ts); the shader only transforms a
 * pixel into each card's local space, so no trigonometry runs per pixel.
 *
 * Two colours, no blending. The void is always uBase and never dithers.
 * A card face adds uHint through the home 4x4 Bayer matrix on 2x2
 * device-pixel cells, so every canvas pixel is exactly one of the two
 * palette colours and alpha is always 1.
 *
 * The card back is one texture, mapped to the palette by luminance and
 * alpha: dark pixels (the sprite's own outline) stay base, mid tones dither
 * sparsely and light pixels dither densely. The shipped back.png works
 * unchanged, and pointing BACKDROP_CARD_BACK_URL at a grayscale or alpha
 * mask PNG of the same aspect changes the backdrop without touching this
 * shader or the game's back.png. Until the texture loads, or if the URL
 * fails, the procedural back below draws instead.
 *
 * The flip is a horizontal scale, not a second texture: uCardMotion.w is the
 * signed cosine of the flip phase. A negative value shows the back sprite,
 * a positive value shows the plain face field. The card dither-fades out as
 * it turns edge-on, so a 1px line never pops into view.
 *
 * Dim: uShade multiplies the whole card field, so a higher dim means a
 * sparser hint dither and fainter cards; it never touches the void. The
 * share is clamped to MAX_HINT_SHARE (10 of 16 Bayer cells), the same
 * contract as the old lattice, so backdrop text keeps its contrast.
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
const float FRAME_S = ${FRAME_SECONDS};
const int SMEAR_SAMPLES = 2;

uniform vec3 uBase;
uniform vec3 uHint;
uniform float uShade;
uniform sampler2D uCardBack;
uniform float uHasCardBack;
uniform vec4 uCards[CARD_COUNT];
uniform vec4 uCardMotion[CARD_COUNT];
uniform vec2 uCardSize[CARD_COUNT];

out vec4 fragColor;

const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);
const float FACE_LIGHT = 0.62;
const float BACK_DARK_LIGHT = 0.34;
const float BACK_LIGHT_LIGHT = 0.6;
const float BACK_LUMA_CUT = 0.14;
const float BACK_LUMA_FLOOR = 0.16;
const float BACK_LUMA_CEIL = 0.62;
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

float cardBackLight(vec2 point, vec2 halfSize) {
	vec2 uv = vec2(0.5) + point / (2.0 * halfSize);
	vec4 texel = texture(uCardBack, uv);
	float luma = dot(texel.rgb, LUMA);
	float shape = step(BACK_LUMA_CUT, luma) * step(0.5, texel.a);
	float level = smoothstep(BACK_LUMA_FLOOR, BACK_LUMA_CEIL, luma);
	return mix(BACK_DARK_LIGHT, BACK_LIGHT_LIGHT, level) * shape;
}

float cardFaceLight(vec2 point, vec2 halfSize, float flip) {
	if (flip >= 0.0) return FACE_LIGHT;
	if (uHasCardBack > 0.5) return cardBackLight(point, halfSize);
	return proceduralBack(point, halfSize);
}

void main() {
	vec2 pixel = gl_FragCoord.xy;
	float light = 0.0;

	for (int index = 0; index < CARD_COUNT; index++) {
		vec4 pose = uCards[index];
		vec4 motion = uCardMotion[index];
		vec2 halfSize = uCardSize[index];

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
			float face = cardFaceLight(point, halfSize, flip);
			float borderWidth = min(halfSize.x, halfSize.y) * BORDER_SHARE;
			float border = step(0.0, flip) * step(-borderWidth, boxDistance);
			lit = face * (1.0 - border);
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
					lit = max(lit, trail * cardFaceLight(trailPoint, halfSize, flip));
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
