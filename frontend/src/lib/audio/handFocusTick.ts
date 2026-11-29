/**
 * @file handFocusTick.ts
 * @brief The hand's "focused card changed" cue: one tick per card the player
 * moves across in their own hand.
 *
 * The 3D row (pointer hover, wheel and drag-scroll) and the keyboard hand
 * controls all report their new focus through one ticker, owned by the
 * CardBus, so both paths play the same sound with the same rule. This file
 * holds the rule only: the sound is the settings slider's own `+` cue.
 */

import { storeAudio } from "$stores/audio.svelte";

/** The cue the settings slider plays when its value steps up. */
export const HAND_FOCUS_TICK_SFX = "sfx.ui.tick";

/**
 * A single card change can reach the ticker twice — a key press plus the DOM
 * focus event it moves, a hover plus the wheel snap that follows it. Those
 * reports repeat the same from → to pair, so a repeat inside this window is
 * the same change. Two different pairs are two crossed boundaries and both
 * play, which is why a burst that sweeps several cards still ticks per card.
 */
export const HAND_FOCUS_TICK_REPEAT_MS = 60;

export class HandFocusTicker {
	#focusId: number | null = null;
	#lastPlayedAt = new Map<string, number>();

	/**
	 * @brief Takes `id` as the focus the hand starts from, without a sound.
	 * A row that mounts (or a gesture that begins) already has a card under
	 * the pointer; seeding it means the first card it moves across still
	 * ticks. Never overwrites an established focus.
	 */
	seed(id: number | null): void {
		if (this.#focusId === null) this.#focusId = id;
	}

	/**
	 * @brief Reports the card the hand's focus is now on. Losing focus and
	 * the hand's first card stay silent, so mounting and first owning a card
	 * never click.
	 * @returns True when a tick played.
	 */
	observe(id: number | null, now: number = Date.now()): boolean {
		if (id === null) return false;
		const from = this.#focusId;
		this.#focusId = id;
		if (from === null || from === id) return false;
		const transition = `${from}>${id}`;
		for (const [played, at] of this.#lastPlayedAt) {
			if (now - at >= HAND_FOCUS_TICK_REPEAT_MS) this.#lastPlayedAt.delete(played);
		}
		if (this.#lastPlayedAt.has(transition)) return false;
		this.#lastPlayedAt.set(transition, now);
		storeAudio.playSfx(HAND_FOCUS_TICK_SFX);
		return true;
	}

	reset(): void {
		this.#focusId = null;
		this.#lastPlayedAt.clear();
	}
}
