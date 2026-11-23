/**
 * @file backdropHole.ts
 * @brief The black-hole focal card: fixed anchor, slow z-rotation and a glow
 * whose radius and strength step through a fixed number of quantized phases.
 * The state is pure so the shader uniforms and the tests share one model.
 */

/**
 * Sprite for the focal card: the committed black-hole card (43x60, already
 * in the palette). The owner can point this at another grayscale/alpha or
 * palette sprite later.
 */
export const BACKDROP_HOLE_URL = "/assets/cards/backdrop/black_hole.png";

/** The focal card is a card back, so it keeps the 43:60 card aspect. */
export const BACKDROP_HOLE_ASPECT = 43 / 60;

/** Anchor inside the pane, as a share of width/height. */
export const BACKDROP_HOLE_ANCHOR_X_SHARE = 0.72;
export const BACKDROP_HOLE_ANCHOR_Y_SHARE = 0.36;

/** Card height as a share of the pane's shorter side. */
export const BACKDROP_HOLE_HEIGHT_SHARE = 0.2;

/** Slow in-plane rotation, in radians per second. */
export const BACKDROP_HOLE_SPIN_RAD_S = 0.1;

/** One full glow pulse, in seconds. */
export const BACKDROP_HOLE_PULSE_PERIOD_S = 3.2;

/** Discrete glow stages per pulse. */
export const BACKDROP_HOLE_PHASES = 8;

/**
 * Diffuse glow radius as a multiple of the card half-height: a broad radial
 * falloff (roughly 3-5x), matching bg_full.png, not a ring.
 */
export const BACKDROP_HOLE_GLOW_RADIUS_FACTOR = 3.2;

/** Subtle strength pulse per phase; the glow stays diffuse, never a ring. */
const GLOW_STRENGTH_STEPS = [0.82, 0.86, 0.9, 0.94, 0.98, 0.94, 0.9, 0.86];

export interface BackdropHoleState {
	x: number;
	y: number;
	halfWidth: number;
	halfHeight: number;
	/** In-plane rotation, as cos/sin. */
	cos: number;
	sin: number;
	/** Quantized pulse phase, 0..1, in BACKDROP_HOLE_PHASES steps. */
	pulse: number;
	phaseIndex: number;
	glowRadius: number;
	glowStrength: number;
}

export function backdropHoleState(
	timeSeconds: number,
	widthPx: number,
	heightPx: number
): BackdropHoleState {
	const width = Number.isFinite(widthPx) && widthPx > 1 ? widthPx : 1;
	const height = Number.isFinite(heightPx) && heightPx > 1 ? heightPx : 1;
	const time = Number.isFinite(timeSeconds) ? timeSeconds : 0;
	const shortSide = Math.min(width, height);
	const halfHeight = Math.max(1, (shortSide * BACKDROP_HOLE_HEIGHT_SHARE) / 2);
	const halfWidth = Math.max(1, halfHeight * BACKDROP_HOLE_ASPECT);
	const angle = time * BACKDROP_HOLE_SPIN_RAD_S;
	const phaseIndex =
		((Math.floor((time / BACKDROP_HOLE_PULSE_PERIOD_S) * BACKDROP_HOLE_PHASES) %
			BACKDROP_HOLE_PHASES) +
			BACKDROP_HOLE_PHASES) %
		BACKDROP_HOLE_PHASES;

	return {
		x: width * BACKDROP_HOLE_ANCHOR_X_SHARE,
		y: height * BACKDROP_HOLE_ANCHOR_Y_SHARE,
		halfWidth,
		halfHeight,
		cos: Math.cos(angle),
		sin: Math.sin(angle),
		pulse: phaseIndex / BACKDROP_HOLE_PHASES,
		phaseIndex,
		glowRadius:
			halfHeight * (BACKDROP_HOLE_GLOW_RADIUS_FACTOR + 0.08 * (phaseIndex / BACKDROP_HOLE_PHASES)),
		glowStrength: GLOW_STRENGTH_STEPS[phaseIndex]
	};
}
