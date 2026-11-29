import { describe, it, expect, vi, beforeEach } from "vitest";

vi.mock("$stores/audio.svelte", () => ({ storeAudio: { playSfx: vi.fn() } }));

import {
	HandFocusTicker,
	HAND_FOCUS_TICK_SFX,
	HAND_FOCUS_TICK_REPEAT_MS
} from "$lib/audio/handFocusTick";
import { storeAudio } from "$stores/audio.svelte";

function ticker(): HandFocusTicker {
	return new HandFocusTicker();
}

describe("HandFocusTicker", () => {
	beforeEach(() => {
		vi.mocked(storeAudio.playSfx).mockClear();
	});

	it("stays silent for the card the hand first lands on", () => {
		const focus = ticker();

		expect(focus.observe(7)).toBe(false);
		expect(storeAudio.playSfx).not.toHaveBeenCalled();
	});

	it("plays the slider tick once per card boundary crossed", () => {
		const focus = ticker();

		focus.observe(7, 1000);
		expect(focus.observe(8, 1100)).toBe(true);
		expect(focus.observe(9, 1200)).toBe(true);

		expect(storeAudio.playSfx).toHaveBeenCalledTimes(2);
		expect(storeAudio.playSfx).toHaveBeenCalledWith(HAND_FOCUS_TICK_SFX);
	});

	it("plays nothing when the focus is reported on the same card again", () => {
		const focus = ticker();

		focus.observe(7, 1000);
		expect(focus.observe(7, 1100)).toBe(false);
		expect(focus.observe(7, 1200)).toBe(false);
		expect(storeAudio.playSfx).not.toHaveBeenCalled();
	});

	it("ignores losing focus, so the next card still crosses a boundary", () => {
		const focus = ticker();

		focus.observe(7, 1000);
		expect(focus.observe(null, 1100)).toBe(false);
		expect(focus.observe(8, 1200)).toBe(true);
		expect(storeAudio.playSfx).toHaveBeenCalledTimes(1);
	});

	it("suppresses a card change reported twice inside the repeat window", () => {
		const focus = ticker();

		focus.observe(7, 1000);
		expect(focus.observe(8, 1010)).toBe(true);
		expect(focus.observe(7, 1020)).toBe(true);
		expect(focus.observe(8, 1030)).toBe(false);
		expect(storeAudio.playSfx).toHaveBeenCalledTimes(2);
	});

	it("plays that same card change again once the window has passed", () => {
		const focus = ticker();

		focus.observe(7, 1000);
		expect(focus.observe(8, 1010)).toBe(true);
		expect(focus.observe(7, 1020)).toBe(true);
		expect(focus.observe(8, 1030)).toBe(false);

		expect(focus.observe(7, 1200)).toBe(true);
		expect(focus.observe(8, 1210)).toBe(true);
		expect(storeAudio.playSfx).toHaveBeenCalledTimes(4);
	});

	it("seeds a cold baseline without a sound so the first scroll step ticks", () => {
		const focus = ticker();

		focus.seed(7);
		expect(storeAudio.playSfx).not.toHaveBeenCalled();

		expect(focus.observe(8)).toBe(true);
		expect(storeAudio.playSfx).toHaveBeenCalledTimes(1);
	});

	it("keeps an established focus when a seed is offered", () => {
		const focus = ticker();

		focus.observe(7, 1000);
		focus.observe(8, 1100);
		focus.seed(1);
		expect(focus.observe(9, 1200)).toBe(true);
		expect(storeAudio.playSfx).toHaveBeenCalledTimes(2);
	});

	it("starts from a clean slate after reset", () => {
		const focus = ticker();

		focus.observe(7, 1000);
		focus.observe(8, 1100);
		focus.reset();

		expect(focus.observe(9, 1200)).toBe(false);
		expect(storeAudio.playSfx).toHaveBeenCalledTimes(1);
	});
});
