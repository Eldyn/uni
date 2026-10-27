/**
 * @file cameraImpulse.svelte.ts
 * @brief The single owner of the board camera's transient motion.
 *
 * Writers (the landing impact, the damage knockback) fire parsed impulses
 * (cameraImpulse.ts); this store owns their lifetime — the budget cap, the
 * composition and the settle-back-to-rest. Scene3D composes the published
 * offset and zoom onto the rig's base position; the rig itself stays a pure,
 * viewport-derived value.
 */

import { gsap } from "gsap";
import {
	CAMERA_IMPULSE_LIMITS,
	punchOffset,
	shakeOffset,
	zoomFactorAt,
	type CameraImpulse
} from "$components/game/three/camera/cameraImpulse";
import { ZERO_CAMERA_OFFSET, type CameraOffset } from "$components/game/layout/cameraRig";
import { storeRenderSettings } from "./renderSettings.svelte";
import { storeFxBudget } from "./fxBudget.svelte";

/** One live impulse and how far through its envelope it has run. */
interface ImpulseContribution {
	impulse: CameraImpulse;
	progress: number;
}

/** The world-space displacement of one impulse at `progress`. A zoom
 *  contributes a factor, not a displacement, so it publishes through the
 *  zoom channel instead. */
function contributionOffset(impulse: CameraImpulse, progress: number): CameraOffset {
	switch (impulse.kind) {
		case "shake":
			return shakeOffset(impulse, progress);
		case "punch":
			return punchOffset(impulse, progress);
		default:
			return ZERO_CAMERA_OFFSET;
	}
}

class StoreCameraImpulse {
	/** The summed displacement of every live impulse. A NEW object on every
	 *  publish, so the $state.raw assignment fires reactivity. */
	offset = $state.raw<Readonly<CameraOffset>>(ZERO_CAMERA_OFFSET);

	/** The multiplied zoom factor of every live impulse, clamped 0.5..2. */
	zoom = $state(1);

	// Map iteration order is insertion order, and ids only grow, so the first
	// entry is always the oldest impulse — the one the cap drops.
	#contributions = new Map<number, ImpulseContribution>();
	#tweens = new Map<number, gsap.core.Tween>();
	#nextId = 1;

	get activeCount(): number {
		return this.#contributions.size;
	}

	/** Starts one impulse and returns its id, or null when a gate (the saved
	 *  toggle, reduced motion, animation off, the low tier) or a zero budget
	 *  says the camera must not move. */
	fire(impulse: CameraImpulse): number | null {
		if (!storeRenderSettings.cameraImpulsesActive) return null;
		const cap = storeFxBudget.maxCameraImpulses;
		if (cap < 1) return null;

		const id = this.#nextId;
		this.#nextId += 1;

		// At the cap the oldest impulse gives way: a burst must never exceed the
		// budget, and the oldest is the closest to settling anyway.
		while (this.#contributions.size >= cap) {
			const oldest = this.#contributions.keys().next().value;
			if (oldest === undefined) break;
			this.#remove(oldest);
		}

		this.#contributions.set(id, { impulse, progress: 0 });
		this.#publish();

		const driver = { p: 0 };
		const tween = gsap.to(driver, {
			p: 1,
			duration: impulse.duration,
			ease: "none",
			onUpdate: () => {
				const contribution = this.#contributions.get(id);
				if (!contribution) return;
				contribution.progress = driver.p;
				this.#publish();
			},
			onComplete: () => this.#remove(id)
		});
		// A zero-length tween finishes inside `gsap.to`, so its contribution is
		// already gone by now: tracking the finished tween would leave a dead
		// entry behind for the rest of the session.
		if (this.#contributions.has(id)) this.#tweens.set(id, tween);
		return id;
	}

	/** Stops one impulse by id; its contribution snaps out of the composition. */
	cancel(id: number): void {
		if (!this.#contributions.has(id)) return;
		this.#remove(id);
	}

	/** Stops every live impulse and puts the camera back at rest. */
	clear(): void {
		for (const tween of this.#tweens.values()) tween.kill();
		this.#tweens.clear();
		this.#contributions.clear();
		this.#publish();
	}

	/** Drops one impulse entirely — tween and contribution — then republishes
	 *  so the camera reflects what is actually live. */
	#remove(id: number): void {
		const tween = this.#tweens.get(id);
		this.#tweens.delete(id);
		this.#contributions.delete(id);
		tween?.kill();
		this.#publish();
	}

	#publish(): void {
		let x = 0;
		let y = 0;
		let z = 0;
		let zoom = 1;
		for (const { impulse, progress } of this.#contributions.values()) {
			const offset = contributionOffset(impulse, progress);
			x += offset.x;
			y += offset.y;
			z += offset.z;
			if (impulse.kind === "zoom") zoom *= zoomFactorAt(impulse, progress);
		}
		this.offset = { x, y, z };
		const { zoomFactorMin, zoomFactorMax } = CAMERA_IMPULSE_LIMITS;
		this.zoom = Math.min(zoomFactorMax, Math.max(zoomFactorMin, zoom));
	}
}

export const storeCameraImpulse = new StoreCameraImpulse();
