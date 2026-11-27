/**
 * @file damageFx.svelte.ts
 * @brief Coordinates screen vignette damage flash and knockback camera punch
 * when a player receives draw damage, and the same flash for a binding's
 * `screenFlash` step.
 */
import { gsap } from "gsap";
import { storeCameraImpulse } from "$stores/cameraImpulse.svelte";
import { storeAnimation } from "$stores/animation.svelte";

/** The overlay tint as a CSS `r, g, b` triple when nothing else is set. */
export const DEFAULT_FLASH_RGB = "255, 20, 20";
/** The centre and edge stops of the draw-damage vignette. */
export const DEFAULT_FLASH_INNER_RGB = "255, 0, 0";
export const DEFAULT_FLASH_EDGE_RGB = "180, 0, 0";

/** One authored flash: tint, peak, fade and an optional camera punch. */
export interface ScreenFlashOptions {
	/** Tint as `#rrggbb`; the default red when absent or malformed. */
	color?: string;
	/** Peak overlay opacity, clamped to 0..1. */
	intensity: number;
	/** Fade-out seconds at speed 1. */
	duration: number;
	/** Camera punch distance; 0 skips the punch. */
	punch: number;
}

const HEX_COLOR = /^#([0-9a-fA-F]{6})$/;

function channelsOf(color: string | undefined): [number, number, number] | null {
	const match = color === undefined ? null : HEX_COLOR.exec(color);
	if (match === null) return null;
	const value = Number.parseInt(match[1], 16);
	return [(value >> 16) & 0xff, (value >> 8) & 0xff, value & 0xff];
}

/** `#rrggbb` to the CSS `r, g, b` triple the overlay gradient reads. */
export function flashRgb(color: string | undefined): string {
	const channels = channelsOf(color);
	if (channels === null) return DEFAULT_FLASH_RGB;
	return `${channels[0]}, ${channels[1]}, ${channels[2]}`;
}

/** The inner stop: the authored colour, or the old draw-damage red. */
export function flashInnerRgb(color: string | undefined): string {
	return channelsOf(color) === null ? DEFAULT_FLASH_INNER_RGB : flashRgb(color);
}

/** The edge stop: darker than the authored colour, or the old draw red. */
export function flashEdgeRgb(color: string | undefined): string {
	const channels = channelsOf(color);
	if (channels === null) return DEFAULT_FLASH_EDGE_RGB;
	return channels.map((channel) => Math.round(channel * 0.7)).join(", ");
}

class StoreDamageFx {
	/** 0 to 1 intensity of the red damage flash overlay on the screen vignette. */
	flashOpacity = $state(0);
	/** The overlay tint as a CSS `r, g, b` triple. */
	flashColor = $state(DEFAULT_FLASH_RGB);
	/** The gradient's centre and edge stops. */
	flashInnerColor = $state(DEFAULT_FLASH_INNER_RGB);
	flashEdgeColor = $state(DEFAULT_FLASH_EDGE_RGB);

	#flashTween: gsap.core.Tween | null = null;

	triggerDamage(count: number): void {
		if (!storeAnimation.enabled || typeof window === "undefined") return;

		const speed = Math.max(0.1, storeAnimation.speedMultiplier);
		const intensity = Math.min(1, 0.4 + count * 0.15);
		const punchDistance = Math.min(0.45, 0.08 + count * 0.04);

		// Flash vignette
		this.#flashTween?.kill();
		this.flashColor = DEFAULT_FLASH_RGB;
		this.flashInnerColor = DEFAULT_FLASH_INNER_RGB;
		this.flashEdgeColor = DEFAULT_FLASH_EDGE_RGB;
		this.flashOpacity = intensity;
		this.#flashTween = gsap.to(this, {
			flashOpacity: 0,
			duration: (0.35 + Math.min(0.35, count * 0.05)) / speed,
			ease: "power2.out",
			onComplete: () => {
				this.flashOpacity = 0;
				this.#flashTween = null;
			}
		});

		// Camera knockback punch: the impulse store owns the envelope and the
		// settle-back-to-rest, so only the strength and window are chosen here.
		const attackS = 0.04 / speed;
		const releaseS = (0.12 + Math.min(0.18, count * 0.02)) / speed;
		storeCameraImpulse.fire({
			kind: "punch",
			axis: "view",
			strength: punchDistance,
			duration: attackS + releaseS
		});
	}

	/**
	 * @brief Plays one tinted overlay flash that always fades to zero.
	 *
	 * A no-op while animations are off (reduced motion included), so the
	 * overlay can never hold or loop.
	 */
	flash(options: ScreenFlashOptions): void {
		if (!storeAnimation.enabled || typeof window === "undefined") return;
		const speed = Math.max(0.1, storeAnimation.speedMultiplier);
		const intensity = Math.min(1, Math.max(0, options.intensity));
		if (intensity <= 0) return;

		this.#flashTween?.kill();
		this.flashColor = flashRgb(options.color);
		this.flashInnerColor = flashInnerRgb(options.color);
		this.flashEdgeColor = flashEdgeRgb(options.color);
		this.flashOpacity = intensity;
		this.#flashTween = gsap.to(this, {
			flashOpacity: 0,
			duration: Math.max(0.05, options.duration) / speed,
			ease: "power2.out",
			onComplete: () => {
				this.flashOpacity = 0;
				this.#flashTween = null;
			}
		});

		if (options.punch > 0) {
			storeCameraImpulse.fire({
				kind: "punch",
				axis: "view",
				strength: Math.min(0.45, options.punch),
				duration: 0.2 / speed
			});
		}
	}

	reset(): void {
		this.#flashTween?.kill();
		this.#flashTween = null;
		this.flashOpacity = 0;
		this.flashColor = DEFAULT_FLASH_RGB;
		this.flashInnerColor = DEFAULT_FLASH_INNER_RGB;
		this.flashEdgeColor = DEFAULT_FLASH_EDGE_RGB;
		storeCameraImpulse.clear();
	}
}

export const storeDamageFx = new StoreDamageFx();
