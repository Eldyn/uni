/**
 * @file screenEffect.svelte.ts
 * @brief The single owner of the transient post-processing stack.
 *
 * Writers (the screenEffect beat renderer, the presentation affliction
 * bridge) fire parsed effects (screenEffect.ts); this store owns their
 * lifetime — the gate, the budget cap and the per-kind composition. The
 * post composer reads the published `values` record and drives its passes
 * from it; the pass mapping itself stays pure.
 */

import { gsap } from "gsap";
import {
	SCREEN_EFFECT_KINDS,
	intensityAt,
	type ScreenEffect,
	type ScreenEffectKind
} from "$components/game/three/post/screenEffect";
import { storeRenderSettings } from "./renderSettings.svelte";
import { storeFxBudget } from "./fxBudget.svelte";

/** One live effect, how far through its envelope it has run, and which
 *  writer fired it (so `clear(source)` can target one writer's stack). */
interface ScreenEffectEntry {
	id: string;
	source: string;
	effect: ScreenEffect;
	progress: number;
}

/** The type already excludes bad records, but `fire` is a runtime boundary:
 *  an unknown kind or a non-finite number must fail the gate, never throw. */
function isScreenEffect(effect: ScreenEffect): boolean {
	return (
		typeof effect === "object" &&
		effect !== null &&
		(SCREEN_EFFECT_KINDS as readonly string[]).includes(effect.kind) &&
		Number.isFinite(effect.intensity) &&
		Number.isFinite(effect.duration)
	);
}

/** A zero-filled record keyed by every kind, so `values` can never leak a
 *  partial record. */
function zeroValues(): Record<ScreenEffectKind, number> {
	const values = {} as Record<ScreenEffectKind, number>;
	for (const kind of SCREEN_EFFECT_KINDS) values[kind] = 0;
	return values;
}

class StoreScreenEffect {
	/** The live entries, oldest first: the head of the array is the entry
	 *  the cap drops. Plain objects; gsap advances each one's `progress`
	 *  through the array's $state proxy. */
	#entries = $state<ScreenEffectEntry[]>([]);

	/** Bumped on every tween tick. `values` reads it, so gsap's writes always
	 *  show up as a fresh record. */
	#frame = $state(0);

	#tweens = new Map<string, gsap.core.Tween>();
	#nextId = 1;

	get activeCount(): number {
		return this.#entries.length;
	}

	/** The composed intensity per kind: the maximum over the live entries of
	 *  that kind of the envelope at each one's own progress. All zeros while
	 *  the screen-effect gate is closed. */
	get values(): Record<ScreenEffectKind, number> {
		// Reading the frame counter pins this getter to every tween tick;
		// gsap advances `progress` behind the $state proxy and the bump is
		// what makes this recompute.
		this.#frame;
		const values = zeroValues();
		if (!storeRenderSettings.screenEffectsActive) return values;
		for (const entry of this.#entries) {
			const { kind, intensity, duration } = entry.effect;
			const level = intensityAt(entry.progress * duration, duration, intensity);
			if (level > values[kind]) values[kind] = level;
		}
		return values;
	}

	/** Starts one effect and returns its id, or null when a gate (the saved
	 *  toggle, reduced motion, animation off, the low tier, a bad record, a
	 *  zero-or-worse duration) or a zero budget says nothing should play. */
	fire(effect: ScreenEffect, source = "beat"): string | null {
		if (!storeRenderSettings.screenEffectsActive) return null;
		if (!isScreenEffect(effect)) return null;
		if (!(effect.duration > 0)) return null;
		const cap = storeFxBudget.screenStackMax;
		if (cap < 1) return null;

		const id = String(this.#nextId);
		this.#nextId += 1;

		// At the cap the oldest entry gives way: a burst must never exceed the
		// budget, and the oldest is the closest to settling anyway.
		while (this.#entries.length >= cap) {
			const oldest = this.#entries[0];
			if (!oldest) break;
			this.#remove(oldest.id);
		}

		this.#entries.push({ id, source, effect, progress: 0 });

		// gsap must tween the $state proxy, not the raw object, so every
		// advance is a signal write on top of the frame bump.
		const entry = this.#entries[this.#entries.length - 1];
		const tween = gsap.to(entry, {
			progress: 1,
			duration: effect.duration,
			ease: "none",
			onUpdate: () => {
				this.#frame += 1;
			},
			onComplete: () => this.#remove(id)
		});
		// A positive duration cannot finish inside `gsap.to`, so the tween
		// tracked here is always still live.
		this.#tweens.set(id, tween);
		return id;
	}

	/** Stops one effect by id; its value snaps out of the composition. */
	cancel(id: string): void {
		if (!this.#entries.some((entry) => entry.id === id)) return;
		this.#remove(id);
	}

	/** Stops every live effect, or just one writer's. This is also the
	 *  board-desync reset: the stack is torn down between boards. */
	clear(source?: string): void {
		for (const entry of [...this.#entries]) {
			if (source === undefined || entry.source === source) this.#remove(entry.id);
		}
	}

	/** Drops one entry — tween and row — so the composition reflects what is
	 *  actually live. The tween dies after the row is gone, so no callback
	 *  can fire for a removed entry. */
	#remove(id: string): void {
		const tween = this.#tweens.get(id);
		this.#tweens.delete(id);
		const index = this.#entries.findIndex((entry) => entry.id === id);
		if (index >= 0) this.#entries.splice(index, 1);
		tween?.kill();
	}
}

export const storeScreenEffect = new StoreScreenEffect();
