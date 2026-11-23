/**
 * @file backdropCards.ts
 * @brief Deterministic card flow for the Shop and My Collection backdrop.
 * Each card travels a straight-ish lane, sways on a slow lateral curve and
 * wobbles gently around its travel direction. The fragment shader only
 * receives the per-frame pose uniforms below, so no trigonometry runs per
 * pixel.
 */

import { BACKDROP_FACE_COUNT } from "$lib/shop/cardFaceAtlas";

/** Cards drawn at once. Must match the shader's CARD_COUNT. */
export const BACKDROP_CARD_COUNT = 11;

/** Card back aspect: the shipped back.png is 43x60. */
export const BACKDROP_CARD_ASPECT = 43 / 60;

/** Largest lateral sway, as a share of the pane's shorter side. */
export const BACKDROP_FLOW_CURVE_MAX_SHARE = 0.0065;

/** Largest wobble around the travel direction, in radians. */
export const BACKDROP_FLOW_WOBBLE_MAX_RAD = 0.17;

const TAU = Math.PI * 2;

/** Full front-to-front flip period range, in seconds. */
const FLIP_PERIOD_MIN_S = 5.5;
const FLIP_PERIOD_MAX_S = 9.5;

/** Travel speed as a share of the pane's shorter side, per second. */
const SPEED_MIN_SHARE = 0.014;
const SPEED_MAX_SHARE = 0.036;

/** Card height as a share of the pane's shorter side. */
const CARD_HEIGHT_MIN_SHARE = 0.15;
const CARD_HEIGHT_MAX_SHARE = 0.22;

/** Lateral sway amplitude, as a share of the shorter side (about 2-6 px). */
const CURVE_AMPLITUDE_MIN_SHARE = 0.0025;
const CURVE_AMPLITUDE_MAX_SHARE = BACKDROP_FLOW_CURVE_MAX_SHARE;
const CURVE_PERIOD_MIN_S = 6;
const CURVE_PERIOD_MAX_S = 14;

/** Orientation wobble around the travel direction (about 5-10 degrees). */
const WOBBLE_MIN_RAD = 0.1;
const WOBBLE_MAX_RAD = BACKDROP_FLOW_WOBBLE_MAX_RAD;
const WOBBLE_PERIOD_MIN_S = 5;
const WOBBLE_PERIOD_MAX_S = 11;

/** Room left outside the pane so a card can leave before it wraps. */
const WRAP_PADDING_PX = 8;

export interface BackdropCardPoses {
	/** vec4 per card: centre x, centre y, cos(angle), sin(angle). */
	cards: Float32Array;
	/** vec4 per card: vx, vy (device px/s), wobble rate (rad/s), flip scale. */
	motion: Float32Array;
	/** vec4 per card: half width, half height, face value, unused. */
	size: Float32Array;
}

/** A stable 0..1 value for an integer seed, identical on every engine. */
function random(seed: number): number {
	let value = (seed + 0x6d2b79f5) | 0;
	value = Math.imul(value ^ (value >>> 15), value | 1);
	value ^= value + Math.imul(value ^ (value >>> 7), value | 61);
	return ((value ^ (value >>> 14)) >>> 0) / 0x100000000;
}

/** Wraps a value into [minimum, maximum). */
export function wrapCard(value: number, minimum: number, maximum: number): number {
	const span = maximum - minimum;
	return minimum + ((((value - minimum) % span) + span) % span);
}

/** The face a card shows for a given respawn; cycles as it wraps offscreen. */
export function backdropCardFace(index: number, respawn: number): number {
	const value = Math.floor(random(index * 131 + respawn * 17 + 7) * BACKDROP_FACE_COUNT);
	return Math.min(BACKDROP_FACE_COUNT - 1, Math.max(0, value));
}

/** A card's half diagonal: the farthest its silhouette reaches from centre. */
function halfDiagonal(halfWidth: number, halfHeight: number): number {
	return Math.hypot(halfWidth, halfHeight);
}

/**
 * Poses for every card at `timeSeconds`, in device pixels.
 *
 * Cards wrap on a torus that is the pane plus a margin of the largest card
 * half diagonal, so a card leaves the pane completely before it reappears.
 * The face value changes only when that wrap happens, which is offscreen.
 */
export function backdropCardPoses(
	timeSeconds: number,
	widthPx: number,
	heightPx: number
): BackdropCardPoses {
	const width = Number.isFinite(widthPx) && widthPx > 1 ? widthPx : 1;
	const height = Number.isFinite(heightPx) && heightPx > 1 ? heightPx : 1;
	const time = Number.isFinite(timeSeconds) ? timeSeconds : 0;
	const shortSide = Math.min(width, height);

	const halfWidths: number[] = [];
	const halfHeights: number[] = [];
	let margin = WRAP_PADDING_PX;

	for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
		const spread = random(index * 12 + 1);
		const cardHeight =
			shortSide *
			(CARD_HEIGHT_MIN_SHARE + (CARD_HEIGHT_MAX_SHARE - CARD_HEIGHT_MIN_SHARE) * spread);
		const halfHeight = Math.max(1, cardHeight / 2);
		const halfWidth = Math.max(1, halfHeight * BACKDROP_CARD_ASPECT);
		halfWidths.push(halfWidth);
		halfHeights.push(halfHeight);
		margin = Math.max(margin, halfDiagonal(halfWidth, halfHeight) + WRAP_PADDING_PX);
	}

	const spanX = width + margin * 2;
	const spanY = height + margin * 2;

	const cards = new Float32Array(BACKDROP_CARD_COUNT * 4);
	const motion = new Float32Array(BACKDROP_CARD_COUNT * 4);
	const size = new Float32Array(BACKDROP_CARD_COUNT * 4);

	for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
		const halfWidth = halfWidths[index];
		const halfHeight = halfHeights[index];

		const originX = -margin + random(index * 12 + 2) * spanX;
		const originY = -margin + random(index * 12 + 3) * spanY;
		const direction = random(index * 12 + 4) * TAU;
		const speedShare =
			SPEED_MIN_SHARE + (SPEED_MAX_SHARE - SPEED_MIN_SHARE) * random(index * 12 + 5);
		const speed = shortSide * speedShare;

		const curveAmplitude =
			shortSide *
			(CURVE_AMPLITUDE_MIN_SHARE +
				(CURVE_AMPLITUDE_MAX_SHARE - CURVE_AMPLITUDE_MIN_SHARE) * random(index * 12 + 6));
		const curvePeriod =
			CURVE_PERIOD_MIN_S + (CURVE_PERIOD_MAX_S - CURVE_PERIOD_MIN_S) * random(index * 12 + 7);
		const curvePhase = random(index * 12 + 8) * TAU;
		const curve = (TAU * time) / curvePeriod + curvePhase;

		const wobbleAmplitude =
			WOBBLE_MIN_RAD + (WOBBLE_MAX_RAD - WOBBLE_MIN_RAD) * random(index * 12 + 9);
		const wobblePeriod =
			WOBBLE_PERIOD_MIN_S + (WOBBLE_PERIOD_MAX_S - WOBBLE_PERIOD_MIN_S) * random(index * 12 + 10);
		const wobblePhase = random(index * 12 + 11) * TAU;
		const wobble = (TAU * time) / wobblePeriod + wobblePhase;

		const flipPeriod =
			FLIP_PERIOD_MIN_S + (FLIP_PERIOD_MAX_S - FLIP_PERIOD_MIN_S) * random(index * 12 + 13);
		const flipPhase = random(index * 12 + 14) * TAU + (TAU * time) / flipPeriod;

		const alongX = Math.cos(direction);
		const alongY = Math.sin(direction);
		const acrossX = -alongY;
		const acrossY = alongX;
		const lateral = curveAmplitude * Math.sin(curve);
		const lateralRate = curveAmplitude * (TAU / curvePeriod) * Math.cos(curve);

		const lineX = originX + alongX * speed * time;
		const lineY = originY + alongY * speed * time;
		const x = wrapCard(lineX + acrossX * lateral, -margin, width + margin);
		const y = wrapCard(lineY + acrossY * lateral, -margin, height + margin);

		const wrapsX = Math.floor((lineX + margin) / spanX);
		const wrapsY = Math.floor((lineY + margin) / spanY);
		const face = backdropCardFace(index, wrapsX + wrapsY * 3);

		const angle = direction + wobbleAmplitude * Math.sin(wobble);
		const angleRate = wobbleAmplitude * (TAU / wobblePeriod) * Math.cos(wobble);

		const card = index * 4;
		cards[card] = x;
		cards[card + 1] = y;
		cards[card + 2] = Math.cos(angle);
		cards[card + 3] = Math.sin(angle);

		motion[card] = alongX * speed + acrossX * lateralRate;
		motion[card + 1] = alongY * speed + acrossY * lateralRate;
		motion[card + 2] = angleRate;
		motion[card + 3] = Math.cos(flipPhase);

		size[card] = halfWidth;
		size[card + 1] = halfHeight;
		size[card + 2] = face;
		size[card + 3] = 0;
	}

	return { cards, motion, size };
}
