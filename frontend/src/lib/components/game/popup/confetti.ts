/**
 * @file confetti.ts
 * @brief The end-screen pixel confetti: particle seeds, the 12 fps clock and
 * the kinematics the vertex shader runs.
 *
 * A win throws two volleys of square chips up from the bottom corners; each
 * chip flies an arc (launch velocity plus gravity) and stretches into a smear
 * along its velocity while it moves fast. A loss lets a few muted chips drift
 * down from the top with no smear. The shader in `PixelConfetti.svelte` runs
 * `confettiPositionAt` per vertex; this file keeps the same formula in
 * TypeScript so tests and the still frame can check it.
 */

export type ConfettiVariant = "win" | "lose";

/** Pixel-art animation rate; the clock only advances in whole frames. */
export const CONFETTI_FPS = 12;

/** One chip. Units are CSS pixels and seconds; y grows downwards. */
export interface ConfettiParticle {
	x: number;
	y: number;
	vx: number;
	vy: number;
	/** Seconds before the chip appears. */
	delay: number;
	/** Side of the square chip, in CSS pixels. */
	size: number;
	/** Index into the variant palette. */
	colour: number;
}

export interface ConfettiTuning {
	count: number;
	gravity: number;
	/** Seconds after which the layer stops drawing. */
	duration: number;
	/** Smear length per unit of speed, in seconds; 0 turns smears off. */
	smear: number;
	/** The moment the reduced-motion still frame shows. */
	stillTime: number;
	/** CSS custom properties the palette reads, in order. */
	palette: readonly string[];
}

export const CONFETTI_TUNING: Record<ConfettiVariant, ConfettiTuning> = {
	win: {
		count: 180,
		gravity: 900,
		duration: 4.5,
		smear: 1 / CONFETTI_FPS,
		stillTime: 0.75,
		palette: [
			"--redCard",
			"--yellowCard",
			"--blueCard",
			"--greenCard",
			"--accent",
			"--gold",
			"--success"
		]
	},
	lose: {
		count: 48,
		gravity: 12,
		duration: 7,
		smear: 0,
		stillTime: 2.5,
		palette: ["--text", "--border", "--surface-violet", "--blueCard"]
	}
};

/** A small seeded PRNG (mulberry32) so a seed always throws the same chips. */
export function seededRandom(seed: number): () => number {
	let state = seed >>> 0;
	return () => {
		state = (state + 0x6d2b79f5) >>> 0;
		let value = state;
		value = Math.imul(value ^ (value >>> 15), value | 1);
		value ^= value + Math.imul(value ^ (value >>> 7), value | 61);
		return ((value ^ (value >>> 14)) >>> 0) / 4294967296;
	};
}

/** Builds the chips of one variant for a viewport of `width` x `height`. */
export function createConfetti(
	variant: ConfettiVariant,
	width: number,
	height: number,
	seed: number
): ConfettiParticle[] {
	const random = seededRandom(seed);
	const tuning = CONFETTI_TUNING[variant];
	const particles: ConfettiParticle[] = [];
	for (let index = 0; index < tuning.count; index++) {
		const colour = Math.floor(random() * tuning.palette.length);
		if (variant === "win") {
			const fromLeft = index % 2 === 0;
			const volley = index < tuning.count / 2 ? 0 : 1;
			// INFO: the launch speed is picked so the apex lands in the top
			// half: v^2 / 2g between 45% and 95% of the height.
			const rise = Math.sqrt(2 * tuning.gravity * height * (0.45 + random() * 0.5));
			const spread = width * (0.25 + random() * 0.55);
			particles.push({
				x: fromLeft ? -8 : width + 8,
				y: height + 8,
				vx: (fromLeft ? 1 : -1) * (spread / (rise / tuning.gravity) / 2),
				vy: -rise,
				delay: volley * 1.1 + random() * 0.35,
				size: 4 + Math.floor(random() * 3) * 2,
				colour
			});
		} else {
			particles.push({
				x: random() * width,
				y: -12 - random() * height * 0.3,
				vx: (random() - 0.5) * 16,
				vy: 30 + random() * 40,
				delay: random() * 2.5,
				size: 3 + Math.floor(random() * 2) * 2,
				colour
			});
		}
	}
	return particles;
}

/** The clock snapped to whole 12 fps frames. */
export function quantizeTime(seconds: number): number {
	return Math.floor(Math.max(0, seconds) * CONFETTI_FPS) / CONFETTI_FPS;
}

/** Where a chip is at time `t`, and its velocity; null before it appears. */
export function confettiPositionAt(
	particle: ConfettiParticle,
	gravity: number,
	t: number
): { x: number; y: number; vx: number; vy: number } | null {
	const local = t - particle.delay;
	if (local < 0) return null;
	return {
		x: particle.x + particle.vx * local,
		y: particle.y + particle.vy * local + 0.5 * gravity * local * local,
		vx: particle.vx,
		vy: particle.vy + gravity * local
	};
}

/** The longest smear, in chip sizes, past the chip itself. */
export const SMEAR_CAP = 2.5;

/** The smear length of a chip: its size plus the distance of one frame. */
export function smearLength(size: number, speed: number, smear: number): number {
	return size + Math.min(speed * smear, size * SMEAR_CAP);
}

/** Reads `#rgb` or `#rrggbb` into 0..1 channels; unknown input is grey. */
export function parseHexColour(value: string): [number, number, number] {
	const hex = value.trim().replace(/^#/, "");
	const full =
		hex.length === 3
			? hex
					.split("")
					.map((digit) => digit + digit)
					.join("")
			: hex;
	if (!/^[0-9a-f]{6}$/i.test(full)) return [0.6, 0.6, 0.6];
	return [0, 2, 4].map((offset) => parseInt(full.slice(offset, offset + 2), 16) / 255) as [
		number,
		number,
		number
	];
}
