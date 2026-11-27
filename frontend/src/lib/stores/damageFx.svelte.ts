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

/** `#rrggbb` to the CSS `r, g, b` triple the overlay gradient reads. */
export function flashRgb(color: string | undefined): string {
	const match = color === undefined ? null : HEX_COLOR.exec(color);
	if (match === null) return DEFAULT_FLASH_RGB;
	const value = Number.parseInt(match[1], 16);
	return `${(value >> 16) & 0xff}, ${(value >> 8) & 0xff}, ${value & 0xff}`;
}

class StoreDamageFx {
	/** 0 to 1 intensity of the red damage flash overlay on the screen vignette. */
	flashOpacity = $state(0);
	/** The overlay tint as a CSS `r, g, b` triple. */
	flashColor = $state(DEFAULT_FLASH_RGB);

	#flashTween: gsap.core.Tween | null = null;

	triggerDamage(count: number): void {
		if (!storeAnimation.enabled || typeof window === "undefined") return;

		const speed = Math.max(0.1, storeAnimation.speedMultiplier);
		const intensity = Math.min(1, 0.4 + count * 0.15);
		const punchDistance = Math.min(0.45, 0.08 + count * 0.04);

		// Flash vignette
		this.#flashTween?.kill();
		this.flashColor = DEFAULT_FLASH_RGB;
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
		storeCameraImpulse.clear();
	}
}

export const storeDamageFx = new StoreDamageFx();
