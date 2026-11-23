/**
 * @file backdropCards.ts
 * @brief Deterministic card stream for the Shop and My Collection backdrop.
 * Each card drifts, spins and flips on its own; the fragment shader only
 * receives the per-frame pose uniforms below, so no trigonometry runs per
 * pixel.
 */

/** Cards drawn at once. Must match the shader's CARD_COUNT. */
export const BACKDROP_CARD_COUNT = 11;

/** Card back aspect: the shipped back.png is 43x60. */
export const BACKDROP_CARD_ASPECT = 43 / 60;

const TAU = Math.PI * 2;

/** Full front-to-front flip period range, in seconds. */
const FLIP_PERIOD_MIN_S = 5.5;
const FLIP_PERIOD_MAX_S = 9.5;

/** Spin range, in radians per second. */
const SPIN_MAX_RAD_S = 0.4;

/** Drift speed as a share of the pane's shorter side, per second. */
const SPEED_MIN_SHARE = 0.014;
const SPEED_MAX_SHARE = 0.036;

/** Card height as a share of the pane's shorter side. */
const CARD_HEIGHT_MIN_SHARE = 0.15;
const CARD_HEIGHT_MAX_SHARE = 0.22;

/** Room left outside the pane so a card can leave before it wraps. */
const WRAP_PADDING_PX = 8;

export interface BackdropCardPoses {
	/** vec4 per card: centre x, centre y, cos(angle), sin(angle). */
	cards: Float32Array;
	/** vec4 per card: vx, vy (device px/s), spin (rad/s), signed flip scale. */
	motion: Float32Array;
	/** vec2 per card: half width, half height (device px). */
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

/** A card's half diagonal: the farthest its silhouette reaches from centre. */
function halfDiagonal(halfWidth: number, halfHeight: number): number {
	return Math.hypot(halfWidth, halfHeight);
}

/**
 * Poses for every card at `timeSeconds`, in device pixels.
 *
 * Cards wrap on a torus that is the pane plus a margin of the largest card
 * half diagonal. A card therefore leaves the pane completely before it
 * reappears on the other side, so there is never a pop at an edge.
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
	const size = new Float32Array(BACKDROP_CARD_COUNT * 2);

	for (let index = 0; index < BACKDROP_CARD_COUNT; index += 1) {
		const halfWidth = halfWidths[index];
		const halfHeight = halfHeights[index];

		const originX = -margin + random(index * 12 + 2) * spanX;
		const originY = -margin + random(index * 12 + 3) * spanY;
		const direction = random(index * 12 + 4) * TAU;
		const speedShare =
			SPEED_MIN_SHARE + (SPEED_MAX_SHARE - SPEED_MIN_SHARE) * random(index * 12 + 5);
		const speed = shortSide * speedShare;
		const spin = (random(index * 12 + 6) * 2 - 1) * SPIN_MAX_RAD_S;
		const angle = random(index * 12 + 7) * TAU + spin * time;
		const flipPeriod =
			FLIP_PERIOD_MIN_S + (FLIP_PERIOD_MAX_S - FLIP_PERIOD_MIN_S) * random(index * 12 + 8);
		const flipPhase = random(index * 12 + 9) * TAU + (TAU * time) / flipPeriod;

		const card = index * 4;
		cards[card] = wrapCard(originX + Math.cos(direction) * speed * time, -margin, width + margin);
		cards[card + 1] = wrapCard(
			originY + Math.sin(direction) * speed * time,
			-margin,
			height + margin
		);
		cards[card + 2] = Math.cos(angle);
		cards[card + 3] = Math.sin(angle);

		motion[card] = Math.cos(direction) * speed;
		motion[card + 1] = Math.sin(direction) * speed;
		motion[card + 2] = spin;
		motion[card + 3] = Math.cos(flipPhase);

		size[index * 2] = halfWidth;
		size[index * 2 + 1] = halfHeight;
	}

	return { cards, motion, size };
}
