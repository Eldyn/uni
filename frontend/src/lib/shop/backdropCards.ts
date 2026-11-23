/**
 * @file backdropCards.ts
 * @brief Deterministic card orbits for the Shop and My Collection backdrop.
 * Four slowly drifting poles attract the cards; each card sweeps a large
 * ellipse around one pole, with orientation along the arc tangent plus a
 * small wobble. The shader receives only per-frame pose uniforms, and the
 * trail samples are the same pose function evaluated a few frames back.
 */

import { BACKDROP_FACE_CELL_ASPECT, BACKDROP_FACE_DEFAULT_COUNT } from "$lib/shop/cardFaceAtlas";
import { BACKDROP_MAX_FPS } from "$lib/shop/backdropTiming";
import {
	BACKDROP_HOLE_SWIRL_SHARE,
	backdropHolePull,
	backdropHoleState
} from "$lib/shop/backdropHole";

/** Cards drawn at once. Must match the shader's CARD_COUNT. */
export const BACKDROP_CARD_COUNT = 11;

/** Magnetic poles the cards orbit. */
export const BACKDROP_POLE_COUNT = 4;

/** Card aspect: the whole 86x120 atlas cell, including its frame and pips. */
export const BACKDROP_CARD_ASPECT = BACKDROP_FACE_CELL_ASPECT;

/** Motion smear, off for now; the pose/trail code stays behind this switch. */
export const BACKDROP_TRAIL_ENABLED = false;

/** Trailing ghost samples, one per trail step. */
export const BACKDROP_TRAIL_SAMPLES = 4;

/** Seconds between two trail samples. Decoupled from the draw rate. */
export const BACKDROP_TRAIL_LAG_S = 1 / 12;

/** Orbit speed range, as a share of the pane's shorter side per second. */
export const BACKDROP_ORBIT_SPEED_MIN_SHARE = 0.08;
export const BACKDROP_ORBIT_SPEED_MAX_SHARE = 0.15;

/** Semi-major radius range, as a share of the shorter side. */
export const BACKDROP_ORBIT_RADIUS_MIN_SHARE = 0.42;
export const BACKDROP_ORBIT_RADIUS_MAX_SHARE = 1.1;

/** Smallest minor/major ratio of an orbit (a mild ellipse). */
export const BACKDROP_ORBIT_MINOR_MIN_RATIO = 0.82;

/** Largest wobble around the arc tangent, in radians. */
export const BACKDROP_FLOW_WOBBLE_MAX_RAD = 0.17;

/**
 * Solid card edge half-width at the 900 px reference pane, in device px.
 * Scales with the pane's shorter side so a card never vanishes edge-on.
 */
export const BACKDROP_CARD_EDGE_PX = 3;

/** Minimum projected half-width as a share of the card half-width. */
const CARD_EDGE_MIN_SHARE = 0.02;
const CARD_EDGE_REFERENCE_SHORT_SIDE = 900;

const TAU = Math.PI * 2;

/** Full front-to-front flip period range, in seconds. */
const FLIP_PERIOD_MIN_S = 5.5;
const FLIP_PERIOD_MAX_S = 9.5;

/** Card height as a share of the pane's shorter side. */
const CARD_HEIGHT_MIN_SHARE = 0.15;
const CARD_HEIGHT_MAX_SHARE = 0.22;

/** Orientation wobble around the arc tangent (about 5-10 degrees). */
const WOBBLE_MIN_RAD = 0.1;
const WOBBLE_MAX_RAD = BACKDROP_FLOW_WOBBLE_MAX_RAD;
const WOBBLE_PERIOD_MIN_S = 5;
const WOBBLE_PERIOD_MAX_S = 11;

/** Pole drift, as a share of the shorter side, over a 30-50 s period. */
const POLE_DRIFT_MIN_SHARE = 0.04;
const POLE_DRIFT_MAX_SHARE = 0.08;
const POLE_PERIOD_MIN_S = 30;
const POLE_PERIOD_MAX_S = 50;

/** Room left outside the pane after the card and its trail are offscreen. */
const WRAP_PADDING_PX = 8;

export interface BackdropPole {
	x: number;
	y: number;
	/** Pole drift velocity, in device px/s. */
	vx: number;
	vy: number;
}

export interface BackdropOrbit {
	poleIndex: number;
	major: number;
	minor: number;
	phase: number;
	/** +1 counter-clockwise, -1 clockwise. */
	direction: 1 | -1;
	angularSpeed: number;
	/** Target linear speed, in device px/s. */
	speed: number;
	wobbleAmplitude: number;
	wobblePeriod: number;
	wobblePhase: number;
	flipPeriod: number;
	flipPhase: number;
}

export interface BackdropCardPoses {
	/** vec4 per card: centre x, centre y, cos(angle), sin(angle). */
	cards: Float32Array;
	/** vec4 per card: vx, vy (device px/s), angle rate (rad/s), flip scale. */
	motion: Float32Array;
	/** vec4 per card: half width, half height, face value, edge half-width. */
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
export function backdropCardFace(
	index: number,
	respawn: number,
	faceCount: number = BACKDROP_FACE_DEFAULT_COUNT
): number {
	const count = Math.max(1, Math.floor(faceCount));
	const value = Math.floor(random(index * 131 + respawn * 17 + 7) * count);
	return Math.min(count - 1, Math.max(0, value));
}

/** A card's half diagonal: the farthest its silhouette reaches from centre. */
function halfDiagonal(halfWidth: number, halfHeight: number): number {
	return Math.hypot(halfWidth, halfHeight);
}

function numericSize(widthPx: number, heightPx: number): { width: number; height: number } {
	return {
		width: Number.isFinite(widthPx) && widthPx > 1 ? widthPx : 1,
		height: Number.isFinite(heightPx) && heightPx > 1 ? heightPx : 1
	};
}

interface CardLayout {
	width: number;
	height: number;
	shortSide: number;
	halfWidths: number[];
	halfHeights: number[];
	margin: number;
	spanX: number;
	spanY: number;
}

/** Shared card sizes and the torus margin: card plus its longest trail. */
function cardLayout(widthPx: number, heightPx: number): CardLayout {
	const { width, height } = numericSize(widthPx, heightPx);
	const shortSide = Math.min(width, height);
	const trailAllowance = BACKDROP_TRAIL_ENABLED
		? shortSide * BACKDROP_ORBIT_SPEED_MAX_SHARE * (BACKDROP_TRAIL_SAMPLES * BACKDROP_TRAIL_LAG_S) +
			shortSide * 0.02 +
			WRAP_PADDING_PX
		: WRAP_PADDING_PX;

	const halfWidths: number[] = [];
	const halfHeights: number[] = [];
	let margin = trailAllowance;

	for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
		const spread = random(index * 12 + 1);
		const cardHeight =
			shortSide *
			(CARD_HEIGHT_MIN_SHARE + (CARD_HEIGHT_MAX_SHARE - CARD_HEIGHT_MIN_SHARE) * spread);
		const halfHeight = Math.max(1, cardHeight / 2);
		const halfWidth = Math.max(1, halfHeight * BACKDROP_CARD_ASPECT);
		halfWidths.push(halfWidth);
		halfHeights.push(halfHeight);
		margin = Math.max(margin, halfDiagonal(halfWidth, halfHeight) + trailAllowance);
	}

	return {
		width,
		height,
		shortSide,
		halfWidths,
		halfHeights,
		margin,
		spanX: width + margin * 2,
		spanY: height + margin * 2
	};
}

/** Margin the pose wraps on, including the card and its trail. */
export function backdropWrapMargin(widthPx: number, heightPx: number): number {
	return cardLayout(widthPx, heightPx).margin;
}

function poleBase(index: number, width: number, height: number): { x: number; y: number } {
	const insetX = width * 0.15;
	const insetY = height * 0.15;
	return {
		x: insetX + (width - insetX * 2) * random(5000 + index * 17 + 1),
		y: insetY + (height - insetY * 2) * random(5000 + index * 17 + 2)
	};
}

/**
 * Pole positions and drift at `timeSeconds`. Poles wander on two slow sine
 * periods, so the field itself moves without ever jumping.
 */
export function backdropPoles(
	timeSeconds: number,
	widthPx: number,
	heightPx: number
): BackdropPole[] {
	const { width, height } = numericSize(widthPx, heightPx);
	const shortSide = Math.min(width, height);
	const time = Number.isFinite(timeSeconds) ? timeSeconds : 0;
	const poles: BackdropPole[] = [];

	for (let index = 0; index < BACKDROP_POLE_COUNT; index += 1) {
		const base = poleBase(index, width, height);
		const drift =
			shortSide *
			(POLE_DRIFT_MIN_SHARE +
				(POLE_DRIFT_MAX_SHARE - POLE_DRIFT_MIN_SHARE) * random(5000 + index * 17 + 3));
		const periodX =
			POLE_PERIOD_MIN_S + (POLE_PERIOD_MAX_S - POLE_PERIOD_MIN_S) * random(5000 + index * 17 + 4);
		const periodY =
			POLE_PERIOD_MIN_S + (POLE_PERIOD_MAX_S - POLE_PERIOD_MIN_S) * random(5000 + index * 17 + 5);
		const phaseX = random(5000 + index * 17 + 6) * TAU;
		const phaseY = random(5000 + index * 17 + 7) * TAU;
		const swingX = (TAU * time) / periodX + phaseX;
		const swingY = (TAU * time) / periodY + phaseY;

		poles.push({
			x: base.x + drift * Math.sin(swingX),
			y: base.y + drift * Math.cos(swingY),
			vx: drift * (TAU / periodX) * Math.cos(swingX),
			vy: -drift * (TAU / periodY) * Math.sin(swingY)
		});
	}

	return poles;
}

/** The orbit parameters for one card. Pure, deterministic, pane-dependent. */
export function backdropCardOrbit(index: number, widthPx: number, heightPx: number): BackdropOrbit {
	const { width, height } = numericSize(widthPx, heightPx);
	const shortSide = Math.min(width, height);
	const poleIndex = index % BACKDROP_POLE_COUNT;
	const major =
		shortSide *
		(BACKDROP_ORBIT_RADIUS_MIN_SHARE +
			(BACKDROP_ORBIT_RADIUS_MAX_SHARE - BACKDROP_ORBIT_RADIUS_MIN_SHARE) * random(index * 24 + 2));
	const minorRatio =
		BACKDROP_ORBIT_MINOR_MIN_RATIO + (1 - BACKDROP_ORBIT_MINOR_MIN_RATIO) * random(index * 24 + 3);
	const minor = major * minorRatio;
	const speed =
		shortSide *
		(BACKDROP_ORBIT_SPEED_MIN_SHARE +
			(BACKDROP_ORBIT_SPEED_MAX_SHARE - BACKDROP_ORBIT_SPEED_MIN_SHARE) * random(index * 24 + 4));

	return {
		poleIndex,
		major,
		minor,
		phase: random(index * 24 + 5) * TAU,
		direction: random(index * 24 + 6) < 0.5 ? -1 : 1,
		angularSpeed: speed / ((major + minor) / 2),
		speed,
		wobbleAmplitude: WOBBLE_MIN_RAD + (WOBBLE_MAX_RAD - WOBBLE_MIN_RAD) * random(index * 24 + 7),
		wobblePeriod:
			WOBBLE_PERIOD_MIN_S + (WOBBLE_PERIOD_MAX_S - WOBBLE_PERIOD_MIN_S) * random(index * 24 + 8),
		wobblePhase: random(index * 24 + 9) * TAU,
		flipPeriod:
			FLIP_PERIOD_MIN_S + (FLIP_PERIOD_MAX_S - FLIP_PERIOD_MIN_S) * random(index * 24 + 10),
		flipPhase: random(index * 24 + 11) * TAU
	};
}

export interface BackdropCardMotion {
	/** Unwrapped centre, in device px. */
	x: number;
	y: number;
	/** Screen velocity including the pole drift, in device px/s. */
	vx: number;
	vy: number;
	/** Orientation and its rate, in radians and radians/s. */
	angle: number;
	angleRate: number;
	/** Signed flip scale; negative shows the back. */
	flip: number;
}

/**
 * One card's unwrapped orbit state. The pose function wraps the centre on
 * the torus; tests and the trail both read the same analytic values.
 */
export function backdropCardMotion(
	index: number,
	timeSeconds: number,
	widthPx: number,
	heightPx: number,
	attraction = true
): BackdropCardMotion {
	const { width, height } = numericSize(widthPx, heightPx);
	const time = Number.isFinite(timeSeconds) ? timeSeconds : 0;
	const orbit = backdropCardOrbit(index, width, height);
	const pole = backdropPoles(time, width, height)[orbit.poleIndex];
	const theta = orbit.phase + orbit.direction * orbit.angularSpeed * time;
	const sin = Math.sin(theta);
	const cos = Math.cos(theta);
	const dTheta = orbit.direction * orbit.angularSpeed;

	const vxOrbit = -orbit.major * sin * dTheta;
	const vyOrbit = orbit.minor * cos * dTheta;
	const tangent = Math.atan2(vyOrbit, vxOrbit);
	const wobblePhase = orbit.wobblePhase + (TAU * time) / orbit.wobblePeriod;

	let x = pole.x + orbit.major * cos;
	let y = pole.y + orbit.minor * sin;
	if (attraction) {
		const hole = backdropHoleState(time, width, height);
		const dx = hole.x - x;
		const dy = hole.y - y;
		const distance = Math.hypot(dx, dy);
		if (distance > 0.001) {
			const pull = backdropHolePull(distance, Math.min(width, height));
			const swirl = pull * BACKDROP_HOLE_SWIRL_SHARE * orbit.direction;
			x += (dx / distance) * pull - (dy / distance) * swirl;
			y += (dy / distance) * pull + (dx / distance) * swirl;
		}
	}

	return {
		x,
		y,
		vx: vxOrbit + pole.vx,
		vy: vyOrbit + pole.vy,
		angle: tangent + orbit.wobbleAmplitude * Math.sin(wobblePhase),
		angleRate:
			(dTheta * orbit.major * orbit.minor) /
				(orbit.major * orbit.major * sin * sin + orbit.minor * orbit.minor * cos * cos) +
			orbit.wobbleAmplitude * (TAU / orbit.wobblePeriod) * Math.cos(wobblePhase),
		flip: Math.cos(orbit.flipPhase + (TAU * time) / orbit.flipPeriod)
	};
}

/**
 * Poses for every card at `timeSeconds`, in device pixels.
 *
 * Positions wrap on a torus that includes the card and its trail, so both
 * leave the pane completely before the card reappears and its face changes.
 */
export function backdropCardPoses(
	timeSeconds: number,
	widthPx: number,
	heightPx: number,
	faceCount: number = BACKDROP_FACE_DEFAULT_COUNT
): BackdropCardPoses {
	const layout = cardLayout(widthPx, heightPx);

	const cards = new Float32Array(BACKDROP_CARD_COUNT * 4);
	const motion = new Float32Array(BACKDROP_CARD_COUNT * 4);
	const size = new Float32Array(BACKDROP_CARD_COUNT * 4);

	for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
		const state = backdropCardMotion(index, timeSeconds, layout.width, layout.height);

		const x = wrapCard(state.x, -layout.margin, layout.width + layout.margin);
		const y = wrapCard(state.y, -layout.margin, layout.height + layout.margin);
		const wrapsX = Math.floor((state.x + layout.margin) / layout.spanX);
		const wrapsY = Math.floor((state.y + layout.margin) / layout.spanY);
		const face = backdropCardFace(index, wrapsX + wrapsY * 3, faceCount);

		const card = index * 4;
		cards[card] = x;
		cards[card + 1] = y;
		cards[card + 2] = Math.cos(state.angle);
		cards[card + 3] = Math.sin(state.angle);

		motion[card] = state.vx;
		motion[card + 1] = state.vy;
		motion[card + 2] = state.angleRate;
		motion[card + 3] = state.flip;

		const halfWidth = layout.halfWidths[index];
		size[card] = halfWidth;
		size[card + 1] = layout.halfHeights[index];
		size[card + 2] = face;
		size[card + 3] = Math.max(
			halfWidth * CARD_EDGE_MIN_SHARE,
			(BACKDROP_CARD_EDGE_PX * layout.shortSide) / CARD_EDGE_REFERENCE_SHORT_SIDE
		);
	}

	return { cards, motion, size };
}

/**
 * Orbit ellipse uniforms: per card `(pole x, pole y, major, minor)` in device
 * px, used by the shader to draw the thin field lines behind the cards.
 */
export function backdropOrbitUniforms(
	timeSeconds: number,
	widthPx: number,
	heightPx: number
): Float32Array {
	const { width, height } = numericSize(widthPx, heightPx);
	const time = Number.isFinite(timeSeconds) ? timeSeconds : 0;
	const poles = backdropPoles(time, width, height);
	const orbits = new Float32Array(BACKDROP_POLE_COUNT * 4);
	const representative: number[] = new Array(BACKDROP_POLE_COUNT).fill(-1);

	for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
		const orbit = backdropCardOrbit(index, width, height);
		if (representative[orbit.poleIndex] === -1) {
			representative[orbit.poleIndex] = index;
		}
	}

	for (let poleIndex = 0; poleIndex < BACKDROP_POLE_COUNT; poleIndex += 1) {
		const index = representative[poleIndex];
		const pole = poles[poleIndex];
		const offset = poleIndex * 4;
		const orbit = index >= 0 ? backdropCardOrbit(index, width, height) : null;
		orbits[offset] = pole.x;
		orbits[offset + 1] = pole.y;
		orbits[offset + 2] = orbit ? orbit.major : 1;
		orbits[offset + 3] = orbit ? orbit.minor : 1;
	}

	return orbits;
}

/**
 * One pose per trail sample and card: `(centre x, centre y, cos, sin)`.
 * The samples are the same pose function at `t - k / 30 s`, so the trail
 * follows the orbit instead of a straight tangent.
 */
export function backdropTrailPoses(
	timeSeconds: number,
	widthPx: number,
	heightPx: number
): Float32Array {
	const trail = new Float32Array(BACKDROP_TRAIL_SAMPLES * BACKDROP_CARD_COUNT * 4);
	const time = Number.isFinite(timeSeconds) ? timeSeconds : 0;

	for (let lag = 1; lag <= BACKDROP_TRAIL_SAMPLES; lag += 1) {
		const poses = backdropCardPoses(time - lag * BACKDROP_TRAIL_LAG_S, widthPx, heightPx);
		for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
			const destination = ((lag - 1) * BACKDROP_CARD_COUNT + index) * 4;
			const source = index * 4;
			trail[destination] = poses.cards[source];
			trail[destination + 1] = poses.cards[source + 1];
			trail[destination + 2] = poses.cards[source + 2];
			trail[destination + 3] = poses.cards[source + 3];
		}
	}

	return trail;
}
