/**
 * @file damageFx.svelte.ts
 * @brief Coordinates screen vignette damage flash and knockback camera punch
 * when a player receives draw damage.
 */
import { gsap } from "gsap";
import { storeCameraImpulse } from "$stores/cameraImpulse.svelte";
import { storeAnimation } from "$stores/animation.svelte";

class StoreDamageFx {
	/** 0 to 1 intensity of the red damage flash overlay on the screen vignette. */
	flashOpacity = $state(0);

	#flashTween: gsap.core.Tween | null = null;

	triggerDamage(count: number): void {
		if (!storeAnimation.enabled || typeof window === "undefined") return;

		const speed = Math.max(0.1, storeAnimation.speedMultiplier);
		const intensity = Math.min(1, 0.4 + count * 0.15);
		const punchDistance = Math.min(0.45, 0.08 + count * 0.04);

		// Flash vignette
		this.#flashTween?.kill();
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

	reset(): void {
		this.#flashTween?.kill();
		this.#flashTween = null;
		this.flashOpacity = 0;
		storeCameraImpulse.clear();
	}
}

export const storeDamageFx = new StoreDamageFx();
